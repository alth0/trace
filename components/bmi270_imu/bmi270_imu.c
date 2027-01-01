/**
 * @file bmi270_imu.c
 * @brief BMI270 SPI setup, register access, and motion-data streaming.
 */

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "bmi2.h"
#include "bmi270.h"
#include "bmi270_imu.h"
#include "bmi270_scale.h"

/** Default gyroscope offset compensation table. */
__attribute__((used, section(".rodata")))
static const uint8_t bmi270_gyr_off_comp_tbl[8] = {
    0x49, 0x42, 0x5f, 0x32, 0x32, 0x31, 0x31, 0x00
};

/** Logging tag for BMI270-related messages. */
static const char *TAG = "BMI270";

/** SPI device handle shared by the connection check and sensor driver. */
static spi_device_handle_t imu_spi;

/** True after the BMI270 SPI device has been registered. */
static bool imu_spi_ready;

/* ESP-IDF numbers the SPI2 and SPI3 host enums from one. */
#define BMI270_SPI_HOST (CONFIG_MT07_BOARD_IMU_SPI_HOST == 3 ? SPI3_HOST : SPI2_HOST)

/** Address of the BMI270 chip-ID register. */
#define BMI270_REG_CHIP_ID        0x00
/** Expected value of the BMI270 chip-ID register. */
#define BMI270_EXPECTED_ID        0x24
/** Maximum register-data burst accepted by the SPI callbacks. */
#define BMI270_SPI_BURST_SIZE     32
/** SPI transaction buffer size, including address and dummy bytes. */
#define BMI270_SPI_MAX_TRANSFER   (BMI270_SPI_BURST_SIZE + 2)

/* A dummy SPI transaction selects SPI mode before the chip-ID read. */
esp_err_t bmi270_test_connection(void) {
    if (CONFIG_MT07_PIN_IMU_MOSI < 0 || CONFIG_MT07_PIN_IMU_MISO < 0 ||
        CONFIG_MT07_PIN_IMU_SCK < 0 || CONFIG_MT07_PIN_IMU_CS < 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    ESP_LOGI(TAG, "--- Initializing SPI for BMI270 ---");

    spi_bus_config_t buscfg = {
        .miso_io_num = CONFIG_MT07_PIN_IMU_MISO,
        .mosi_io_num = CONFIG_MT07_PIN_IMU_MOSI,
        .sclk_io_num = CONFIG_MT07_PIN_IMU_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BMI270_SPI_MAX_TRANSFER,
    };

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = CONFIG_MT07_IMU_SPI_CLOCK_HZ,
        .mode = 0,                         // SPI Mode 0 (or 3)
        .spics_io_num = CONFIG_MT07_PIN_IMU_CS,
        .queue_size = 1,
    };

    esp_err_t ret = spi_bus_initialize(BMI270_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus initialization failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = spi_bus_add_device(BMI270_SPI_HOST, &devcfg, &imu_spi);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BMI270 SPI device initialization failed: %s", esp_err_to_name(ret));
        return ret;
    }
    imu_spi_ready = true;

    // Dummy read to switch BMI270 from I2C mode to SPI mode on CSB rising edge
    uint8_t dummy_tx[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t dummy_rx[3] = {0};
    spi_transaction_t t_dummy = {
        .length = 24,
        .tx_buffer = dummy_tx,
        .rx_buffer = dummy_rx,
    };
    ret = spi_device_transmit(imu_spi, &t_dummy);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BMI270 SPI mode switch failed: %s", esp_err_to_name(ret));
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(10));

    // Actual CHIP_ID read: [Reg Address + Read Bit (0x80), Dummy Byte, Data Byte]
    uint8_t tx_data[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t rx_data[3] = {0};
    spi_transaction_t t = {
        .length = 24, // 3 bytes = 24 bits
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };

    ret = spi_device_transmit(imu_spi, &t);
    if (ret == ESP_OK) {
        uint8_t chip_id = rx_data[2]; // Byte 0 = addr, Byte 1 = dummy, Byte 2 = CHIP_ID
        if (chip_id == BMI270_EXPECTED_ID) {
            ESP_LOGI(TAG, "BMI270 SUCCESS! Chip ID read: 0x%02X", chip_id);
            return ESP_OK;
        } else {
            ESP_LOGE(TAG, "BMI270 ERROR! Expected 0x24, but read: 0x%02X", chip_id);
            return ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "SPI Transmit failed: %s", esp_err_to_name(ret));
        return ret;
    }
}

/**
 * @brief Read a burst of BMI270 registers over SPI.
 *
 * The callback skips the address phase and passes the dummy byte through to
 * SensorAPI, which removes it in bmi2_get_regs().
 *
 * @param reg_addr First register address to read.
 * @param data Destination buffer for the dummy byte and register data.
 * @param len Number of bytes after the address, including the dummy byte.
 * @param intf_ptr Pointer to the SPI device handle supplied to the BMI2 API.
 * @return BMI2_OK on success, BMI2_E_INVALID_INPUT for an oversized read,
 *         or BMI2_E_COM_FAIL if the SPI transaction fails.
 */
static BMI2_INTF_RETURN_TYPE bmi270_spi_read(uint8_t reg_addr, uint8_t *data,
                                             uint32_t len, void *intf_ptr) {
    spi_device_handle_t spi = *(spi_device_handle_t *)intf_ptr;
    if (len > BMI270_SPI_MAX_TRANSFER - 1) {
        return BMI2_E_INVALID_INPUT;
    }

    uint8_t tx_data[BMI270_SPI_MAX_TRANSFER] = {0};
    uint8_t rx_data[BMI270_SPI_MAX_TRANSFER] = {0};
    tx_data[0] = reg_addr | 0x80;

    spi_transaction_t transaction = {
        .length = (len + 1) * 8,
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };
    if (spi_device_transmit(spi, &transaction) != ESP_OK) {
        return BMI2_E_COM_FAIL;
    }

    memcpy(data, &rx_data[1], len);
    return BMI2_OK;
}

/**
 * @brief Write a burst of BMI270 registers over SPI.
 *
 * @param reg_addr First register address to write.
 * @param data Source buffer containing the bytes to write.
 * @param len Number of bytes to write; must not exceed
 *            @ref BMI270_SPI_BURST_SIZE.
 * @param intf_ptr Pointer to the SPI device handle supplied to the BMI2 API.
 * @return BMI2_OK on success, BMI2_E_INVALID_INPUT if @p len exceeds the
 *         supported burst size, or BMI2_E_COM_FAIL if the SPI transaction fails.
 */
static BMI2_INTF_RETURN_TYPE bmi270_spi_write(uint8_t reg_addr, const uint8_t *data,
                                              uint32_t len, void *intf_ptr) {
    spi_device_handle_t spi = *(spi_device_handle_t *)intf_ptr;
    if (len > BMI270_SPI_BURST_SIZE) {
        return BMI2_E_INVALID_INPUT;
    }

    uint8_t tx_data[BMI270_SPI_MAX_TRANSFER] = {0};
    tx_data[0] = reg_addr & 0x7F;
    memcpy(&tx_data[1], data, len);

    spi_transaction_t transaction = {
        .length = (len + 1) * 8,
        .tx_buffer = tx_data,
    };
    return spi_device_transmit(spi, &transaction) == ESP_OK ? BMI2_OK : BMI2_E_COM_FAIL;
}

/**
 * @brief Provide the microsecond delay callback required by the BMI2 API.
 *
 * @param period Delay duration in microseconds.
 * @param intf_ptr Interface context; unused by this implementation.
 */
static void bmi270_delay_us(uint32_t period, void *intf_ptr) {
    (void)intf_ptr;
    if ((uint64_t)period * configTICK_RATE_HZ >= 1000000u) {
        const TickType_t ticks = ((uint64_t)period * configTICK_RATE_HZ + 999999u) / 1000000u;
        // Account for a call made just before the next tick.
        vTaskDelay(ticks + 1);
    } else {
        esp_rom_delay_us(period);
    }
}

/**
 * @brief Log a BMI270 API failure and translate its status to ESP-IDF status.
 *
 * @param result Status returned by a BMI2 API call.
 * @param operation Short operation name included in the error log.
 * @return ESP_OK when @p result is BMI2_OK; otherwise ESP_FAIL.
 */
static esp_err_t check_bmi270_result(int8_t result, const char *operation) {
    if (result != BMI2_OK) {
        ESP_LOGE(TAG, "BMI270 %s failed (code %d)", operation, result);
        return ESP_FAIL;
    }
    return ESP_OK;
}

/** Run Bosch CRT with gain compensation enabled and restore the APS setting. */
static int8_t run_crt(struct bmi2_dev *imu) {
    ESP_LOGI(TAG, "Keep the IMU still for BMI270 gyro retrim");
    const uint8_t previous_aps = imu->aps_status;
    int8_t result = bmi2_set_adv_power_save(BMI2_DISABLE, imu);
    if (result == BMI2_OK) {
        result = bmi2_set_gyro_gain(BMI2_ENABLE, imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_do_crt(imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_set_adv_power_save(previous_aps, imu);
    }
    return result;
}

/** Restore sensitivity trim into the volatile user gain registers before enabling the gyro. */
static int8_t restore_gyro_trim(struct bmi2_dev *imu, const bmi270_gyro_trim_t *trim) {
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (trim->gain[axis] > BMI2_GYR_USR_GAIN_X_MASK) {
            return BMI2_E_INVALID_INPUT;
        }
    }
    const uint8_t previous_aps = imu->aps_status;
    uint8_t registers[3];
    int8_t result = bmi2_set_adv_power_save(BMI2_DISABLE, imu);
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_GYR_USR_GAIN_0_ADDR, registers, sizeof(registers), imu);
    }
    if (result == BMI2_OK) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            registers[axis] = (registers[axis] & ~BMI2_GYR_USR_GAIN_X_MASK) | trim->gain[axis];
        }
        result = bmi2_set_regs(BMI2_GYR_USR_GAIN_0_ADDR, registers, sizeof(registers), imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_GYR_USR_GAIN_0_ADDR, registers, sizeof(registers), imu);
    }
    if (result == BMI2_OK) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            if ((registers[axis] & BMI2_GYR_USR_GAIN_X_MASK) != trim->gain[axis]) {
                result = BMI2_E_COM_FAIL;
                break;
            }
        }
    }
    if (result == BMI2_OK) {
        result = bmi2_set_gyro_gain(BMI2_ENABLE, imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_set_adv_power_save(previous_aps, imu);
    }
    return result;
}

/** Restore only the offset bits, preserving the CRT gain enable bit. */
static int8_t restore_foc_trim(struct bmi2_dev *imu, const bmi270_foc_trim_t *foc) {
    const uint8_t previous_aps = imu->aps_status;
    uint8_t registers[7];
    memcpy(registers, foc->offsets, sizeof(registers));
    if (registers[6] & 0xC0u) {
        return BMI2_E_INVALID_INPUT;
    }
    int8_t result = bmi2_set_adv_power_save(BMI2_DISABLE, imu);
    uint8_t flags;
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_GYR_OFF_COMP_6_ADDR, &flags, 1, imu);
    }
    if (result == BMI2_OK) {
        registers[6] |= flags & 0xC0u;
        result = bmi2_set_regs(BMI2_ACC_OFF_COMP_0_ADDR, registers, sizeof(registers), imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_set_accel_offset_comp(BMI2_ENABLE, imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_set_gyro_offset_comp(BMI2_ENABLE, imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_ACC_OFF_COMP_0_ADDR, registers, sizeof(registers), imu);
    }
    if (result == BMI2_OK) {
        const bool enabled = (registers[6] & BMI2_GYR_OFF_COMP_EN_MASK) != 0;
        registers[6] &= 0x3Fu;
        result = enabled && memcmp(registers, foc->offsets, sizeof(registers)) == 0 ? BMI2_OK : BMI2_E_COM_FAIL;
    }
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_NV_CONF_ADDR, &flags, 1, imu);
        if (result == BMI2_OK && !(flags & BMI2_NV_ACC_OFFSET_MASK)) {
            result = BMI2_E_COM_FAIL;
        }
    }
    if (result == BMI2_OK) {
        result = bmi2_set_adv_power_save(previous_aps, imu);
    }
    return result;
}

static struct bmi2_dev imu_device(void) {
    return (struct bmi2_dev){
        .intf = BMI2_SPI_INTF,
        .read = bmi270_spi_read,
        .write = bmi270_spi_write,
        .delay_us = bmi270_delay_us,
        .intf_ptr = &imu_spi,
        .read_write_len = BMI270_SPI_BURST_SIZE,
    };
}

/** Initialize the device, optionally restoring trim or performing the configured test CRT. */
static esp_err_t initialize_imu(struct bmi2_dev *imu, const bmi270_gyro_trim_t *trim,
                                const bmi270_foc_trim_t *foc) {
    if (check_bmi270_result(bmi270_init(imu), "initialization") != ESP_OK) {
        return ESP_FAIL;
    }
    if (trim) {
        esp_err_t err = check_bmi270_result(restore_gyro_trim(imu, trim), "restore gyro trim");
        return err == ESP_OK && foc ? check_bmi270_result(restore_foc_trim(imu, foc), "restore FOC offsets") : err;
    }

#ifdef CONFIG_MT07_IMU_VOLATILE_CRT
    const int8_t result = run_crt(imu);
    if (result == BMI2_OK) {
        ESP_LOGI(TAG, "BMI270 gyro retrim complete. Volatile gain will apply when the gyro starts");
        return ESP_OK;
    }
    // Reset any partial CRT changes and reload the sensor's stored configuration.
    ESP_LOGW(TAG, "BMI270 gyro retrim failed (code %d). Reloading stored sensor trim", result);
    imu->read_write_len = BMI270_SPI_BURST_SIZE;
    return check_bmi270_result(bmi270_init(imu), "initialization after retrim");
#else
    return ESP_OK;
#endif
}

esp_err_t bmi270_calibrate_gyro(bmi270_gyro_trim_t *trim) {
    if (!imu_spi_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!trim) {
        return ESP_ERR_INVALID_ARG;
    }
    struct bmi2_dev imu = imu_device();
    int8_t result = bmi270_init(&imu);
    if (result == BMI2_OK) {
        result = run_crt(&imu);
    }
    bmi270_gyro_trim_t measured;
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_GYR_USR_GAIN_0_ADDR, measured.gain, sizeof(measured.gain), &imu);
    }
    if (check_bmi270_result(result, "gyro retrim") != ESP_OK) {
        return ESP_FAIL;
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        measured.gain[axis] &= BMI2_GYR_USR_GAIN_X_MASK;
    }
    // Verify that the correction can be reloaded after a sensor reset before saving it.
    imu = imu_device();
    esp_err_t err = initialize_imu(&imu, &measured, NULL);
    if (err == ESP_OK) {
        *trim = measured;
    }
    return err;
}

/* Use fixed FOC ranges so the motion checks match the raw data even while
 * SensorAPI changes its ODR and gyro range internally. */
#define FOC_ACCEL_SCALE (8.0f / 32768.0f)
#define FOC_GYRO_SCALE (2000.0f / 32768.0f)
#define FOC_MAX_HORIZONTAL_G 0.035f
#define FOC_MAX_NORM_ERROR_G 0.05f
#define FOC_MAX_GYRO_DPS 3.0f

/* Accessed only by the IMU task, while the blocking FOC function owns SPI. */
static int foc_z_sign;
static bool foc_motion_detected;

static bool foc_level(const float accel[3], const float gyro[3], int sign) {
    const float horizontal = hypotf(accel[0], accel[1]);
    return horizontal <= FOC_MAX_HORIZONTAL_G &&
           fabsf(accel[2] * sign - 1.0f) <= FOC_MAX_NORM_ERROR_G &&
           hypotf(hypotf(gyro[0], gyro[1]), gyro[2]) <= FOC_MAX_GYRO_DPS;
}

static void foc_decode_axes(const uint8_t *bytes, float scale, float axes[3]) {
    for (unsigned axis = 0; axis < 3; ++axis) {
        axes[axis] = (int16_t)((uint16_t)bytes[2 * axis] | ((uint16_t)bytes[2 * axis + 1] << 8)) * scale;
    }
}

/** Check the actual samples consumed by SensorAPI throughout the FOC operation.
 * A read of the other sensor's data does not consume the data-ready flag of
 * the sensor being averaged by SensorAPI.
 */
static BMI2_INTF_RETURN_TYPE foc_spi_read(uint8_t reg_addr, uint8_t *data,
                                        uint32_t len, void *intf_ptr) {
    int8_t result = bmi270_spi_read(reg_addr, data, len, intf_ptr);
    if (result != BMI2_OK || len < 7) {
        return result;
    }
    const uint8_t address = reg_addr & 0x7Fu;
    const uint32_t end = address + len - 1;
    const bool has_accel = address <= BMI2_ACC_X_LSB_ADDR && end >= BMI2_ACC_X_LSB_ADDR + 6;
    const bool has_gyro = address <= BMI2_GYR_X_LSB_ADDR && end >= BMI2_GYR_X_LSB_ADDR + 6;
    if (!has_accel && !has_gyro) {
        return result;
    }
    uint8_t other[7];
    float accel[3], gyro[3];
    if (has_accel) {
        foc_decode_axes(data + 1 + BMI2_ACC_X_LSB_ADDR - address, FOC_ACCEL_SCALE, accel);
    } else {
        result = bmi270_spi_read(BMI2_ACC_X_LSB_ADDR, other, sizeof(other), intf_ptr);
        if (result != BMI2_OK) return result;
        foc_decode_axes(other + 1, FOC_ACCEL_SCALE, accel);
    }
    if (has_gyro) {
        foc_decode_axes(data + 1 + BMI2_GYR_X_LSB_ADDR - address, FOC_GYRO_SCALE, gyro);
    } else {
        result = bmi270_spi_read(BMI2_GYR_X_LSB_ADDR, other, sizeof(other), intf_ptr);
        if (result != BMI2_OK) return result;
        foc_decode_axes(other + 1, FOC_GYRO_SCALE, gyro);
    }
    if (!foc_level(accel, gyro, foc_z_sign)) {
        foc_motion_detected = true;
        return BMI2_E_COM_FAIL;
    }
    return BMI2_OK;
}

static int8_t configure_foc(struct bmi2_dev *imu) {
    struct bmi2_sens_config config[2] = {{.type = BMI2_ACCEL}, {.type = BMI2_GYRO}};
    int8_t result = bmi2_get_sensor_config(config, 2, imu);
    if (result == BMI2_OK) {
        config[0].cfg.acc.odr = BMI2_ACC_ODR_100HZ;
        config[0].cfg.acc.range = BMI2_ACC_RANGE_8G;
        config[1].cfg.gyr.odr = BMI2_GYR_ODR_100HZ;
        config[1].cfg.gyr.range = BMI2_GYR_RANGE_2000;
        result = bmi2_set_sensor_config(config, 2, imu);
    }
    if (result == BMI2_OK) {
        uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
        result = bmi2_sensor_enable(sensors, 2, imu);
    }
    return result;
}

esp_err_t bmi270_calibrate_foc(const bmi270_gyro_trim_t *trim, bmi270_foc_trim_t *foc) {
    if (!imu_spi_ready) return ESP_ERR_INVALID_STATE;
    if (!trim || !foc) return ESP_ERR_INVALID_ARG;
    struct bmi2_dev imu = imu_device();
    if (initialize_imu(&imu, trim, NULL) != ESP_OK) return ESP_FAIL;
    int8_t result = bmi2_set_accel_offset_comp(BMI2_DISABLE, &imu);
    if (result == BMI2_OK) result = bmi2_set_gyro_offset_comp(BMI2_DISABLE, &imu);
    if (result == BMI2_OK) result = configure_foc(&imu);
    if (result != BMI2_OK) return check_bmi270_result(result, "FOC configuration");
    bmi270_delay_us(150000, imu.intf_ptr);
    struct bmi2_sens_data data = {0};
    result = bmi2_get_sensor_data(&data, &imu);
    if (result != BMI2_OK) return check_bmi270_result(result, "FOC precheck");
    foc_z_sign = data.acc.z < 0 ? -1 : 1;
    foc_motion_detected = false;
    imu.read = foc_spi_read;
    /* Confirm a level, stationary raw sensor without any previous FOC offsets. */
    for (unsigned i = 0; i < 20 && result == BMI2_OK; ++i) {
        bmi270_delay_us(20000, imu.intf_ptr);
        result = bmi2_get_sensor_data(&data, &imu);
    }
    if (result == BMI2_OK) {
        const struct bmi2_accel_foc_g_value reference = {.z = 1, .sign = foc_z_sign < 0};
        result = bmi2_perform_accel_foc(&reference, &imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_perform_gyro_foc(&imu);
    }
    if (foc_motion_detected) {
        ESP_LOGW(TAG, "FOC rejected: movement or sensor not level");
        return ESP_ERR_INVALID_STATE;
    }
    imu.read = bmi270_spi_read;
    bmi270_foc_trim_t measured;
    if (result == BMI2_OK) {
        result = bmi2_get_regs(BMI2_ACC_OFF_COMP_0_ADDR, measured.offsets, sizeof(measured.offsets), &imu);
    }
    if (check_bmi270_result(result, "FOC") != ESP_OK) return ESP_FAIL;
    measured.offsets[6] &= 0x3Fu;
    imu = imu_device();
    esp_err_t err = initialize_imu(&imu, trim, &measured);
    if (err == ESP_OK) {
        err = check_bmi270_result(configure_foc(&imu), "FOC verification configuration");
    }
    if (err == ESP_OK) {
        bmi270_delay_us(150000, imu.intf_ptr);
        // Check the actual compensated readings after reset, including -Z mounting.
        imu.read = foc_spi_read;
        float accel[3] = {0}, gyro[3] = {0};
        for (unsigned i = 0; i < 20 && result == BMI2_OK; ++i) {
            bmi270_delay_us(20000, imu.intf_ptr);
            result = bmi2_get_sensor_data(&data, &imu);
            if (result == BMI2_OK) {
                accel[0] += data.acc.x * (FOC_ACCEL_SCALE / 20);
                accel[1] += data.acc.y * (FOC_ACCEL_SCALE / 20);
                accel[2] += data.acc.z * (FOC_ACCEL_SCALE / 20);
                gyro[0] += data.gyr.x * (FOC_GYRO_SCALE / 20);
                gyro[1] += data.gyr.y * (FOC_GYRO_SCALE / 20);
                gyro[2] += data.gyr.z * (FOC_GYRO_SCALE / 20);
            }
        }
        if (result == BMI2_OK &&
            (hypotf(accel[0], accel[1]) > 0.015f || fabsf(accel[2] * foc_z_sign - 1.0f) > 0.02f ||
             hypotf(hypotf(gyro[0], gyro[1]), gyro[2]) > 1.0f)) {
            ESP_LOGW(TAG, "FOC verification rejected residual acceleration or angular rate");
            result = BMI2_E_INVALID_STATUS;
        }
        err = check_bmi270_result(result, "FOC verification");
    }
    if (err == ESP_OK) {
        *foc = measured;
    }
    return err;
}

/**
 * @brief Print a raw sample as the hardware test's CSV row.
 * @param sample Motion sample to print.
 */
static void print_sample(const bmi270_sample_t *sample) {
    const float accel_scale = BMI270_ACCEL_G_PER_COUNT;
    const float gyro_scale = BMI270_GYRO_DPS_PER_COUNT;
    printf("%" PRIu32 ",%.3f,%.3f,%.3f,%.2f,%.2f,%.2f\n", sample->timestamp_ms,
           sample->accel[0] * accel_scale, sample->accel[1] * accel_scale,
           sample->accel[2] * accel_scale, sample->gyro[0] * gyro_scale,
           sample->gyro[1] * gyro_scale, sample->gyro[2] * gyro_scale);
    fflush(stdout);
}

#if defined(CONFIG_MT07_IMU_DRDY) && CONFIG_MT07_PIN_IMU_INT1 >= 0
#define BMI270_USE_DRDY 1
static portMUX_TYPE drdy_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t drdy_us;

static void IRAM_ATTR drdy_isr(void *arg) {
    const int64_t now = esp_timer_get_time();
    BaseType_t wake = pdFALSE;
    portENTER_CRITICAL_ISR(&drdy_lock);
    drdy_us = now;
    portEXIT_CRITICAL_ISR(&drdy_lock);
    vTaskNotifyGiveFromISR((TaskHandle_t)arg, &wake);
    if (wake) {
        portYIELD_FROM_ISR();
    }
}

// Coalesce edges like the sensor's non-FIFO data registers. A notification
// racing the snapshot may wake us again, but cannot reuse the same edge.
static int64_t take_drdy_time(void) {
    portENTER_CRITICAL(&drdy_lock);
    const int64_t timestamp = drdy_us;
    drdy_us = 0;
    portEXIT_CRITICAL(&drdy_lock);
    return timestamp;
}

static esp_err_t start_drdy(struct bmi2_dev *imu) {
    const gpio_config_t input = {
        .pin_bit_mask = 1ULL << CONFIG_MT07_PIN_IMU_INT1,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    esp_err_t err = gpio_config(&input);
    if (err != ESP_OK) {
        return err;
    }
    err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    const uint8_t output = 0x0A, latch = 0x00, map = 0x04;
    int8_t result = bmi2_set_regs(BMI2_INT1_IO_CTRL_ADDR, &output, 1, imu);
    if (result == BMI2_OK) {
        result = bmi2_set_regs(BMI2_INT_LATCH_ADDR, &latch, 1, imu);
    }
    if (result == BMI2_OK) {
        result = bmi2_set_regs(BMI2_INT_MAP_DATA_ADDR, &map, 1, imu);
    }
    if (check_bmi270_result(result, "INT1 data ready") != ESP_OK) {
        return ESP_FAIL;
    }
    ulTaskNotifyTake(pdTRUE, 0);
    take_drdy_time();
    // Adding the handler enables the pin again after CRT or FOC.
    return gpio_isr_handler_add(CONFIG_MT07_PIN_IMU_INT1, drdy_isr, xTaskGetCurrentTaskHandle());
}

static int8_t read_drdy(struct bmi2_dev *imu, struct bmi2_sens_data *data, uint32_t *timestamp_ms) {
    const uint32_t notifications = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(25));
    int64_t edge = take_drdy_time();
    data->status = 0;
    if (!edge) {
        if (notifications) {
            return BMI2_OK;
        }
        // A missed startup edge can leave INT1 high. Read ready data to
        // release it, keeping the rising-edge handler armed throughout.
        uint8_t status;
        int8_t result = bmi2_get_regs(BMI2_STATUS_ADDR, &status, 1, imu);
        if (result != BMI2_OK) {
            return result;
        }
        edge = take_drdy_time();
        if (!edge && (status & (BMI2_DRDY_ACC | BMI2_DRDY_GYR)) != (BMI2_DRDY_ACC | BMI2_DRDY_GYR)) {
            return BMI2_OK;
        }
    }
    *timestamp_ms = (uint32_t)((edge ? edge : esp_timer_get_time()) / 1000);
    // Supply Bosch's parser with its usual register offsets, preserving
    // remapping and gyro cross-axis compensation without reading AUX/time.
    uint8_t frame[BMI2_ACC_GYR_AUX_SENSORTIME_NUM_BYTES] = {BMI2_DRDY_ACC | BMI2_DRDY_GYR};
    int8_t result = bmi2_get_regs(BMI2_ACC_X_LSB_ADDR, frame + BMI2_ACC_START_INDEX,
                                  BMI2_ACC_NUM_BYTES + BMI2_GYR_NUM_BYTES, imu);
    return result == BMI2_OK ? bmi2_parse_sensor_data(frame, data, imu) : result;
}
#endif

/**
 * @brief Run the BMI270 sampling loop in the caller's task.
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each complete motion sample.
 * @param print_csv_header True to print the serial plotter's column names.
 * @return ESP_OK when stopped, or an initialization error.
 */
static esp_err_t stream_samples(bool (*stop_requested)(void),
                                void (*on_sample)(const bmi270_sample_t *),
                                bool print_csv_header, const bmi270_gyro_trim_t *trim,
                                const bmi270_foc_trim_t *foc) {
    if (!imu_spi_ready) {
        ESP_LOGE(TAG, "Cannot start streaming before BMI270 SPI initialization");
        return ESP_ERR_INVALID_STATE;
    }

    struct bmi2_dev imu = imu_device();

    if (initialize_imu(&imu, trim, foc) != ESP_OK) {
        return ESP_FAIL;
    }

    struct bmi2_sens_config sensor_config[2] = {0};
    sensor_config[0].type = BMI2_ACCEL;
    sensor_config[1].type = BMI2_GYRO;
    if (check_bmi270_result(bmi2_get_sensor_config(sensor_config, 2, &imu),
                            "configuration read") != ESP_OK) {
        return ESP_FAIL;
    }

    // Both sensors use the same ODR codes starting at 25 Hz.
    static const uint16_t odr_hz[] = {25, 50, 100, 200, 400, 800};
    uint8_t odr = BMI2_ACC_ODR_25HZ;
    for (size_t i = 0; i < sizeof(odr_hz) / sizeof(odr_hz[0]); ++i) {
        if (odr_hz[i] == CONFIG_MT07_IMU_ODR_HZ) {
            odr += i;
            break;
        }
    }
    const uint8_t accel_range = BMI270_ACCEL_RANGE_G == 2 ? BMI2_ACC_RANGE_2G :
        BMI270_ACCEL_RANGE_G == 4 ? BMI2_ACC_RANGE_4G :
        BMI270_ACCEL_RANGE_G == 8 ? BMI2_ACC_RANGE_8G : BMI2_ACC_RANGE_16G;
    const uint8_t gyro_range = BMI270_GYRO_RANGE_DPS == 125 ? BMI2_GYR_RANGE_125 :
        BMI270_GYRO_RANGE_DPS == 250 ? BMI2_GYR_RANGE_250 :
        BMI270_GYRO_RANGE_DPS == 500 ? BMI2_GYR_RANGE_500 :
        BMI270_GYRO_RANGE_DPS == 1000 ? BMI2_GYR_RANGE_1000 : BMI2_GYR_RANGE_2000;
    sensor_config[0].cfg.acc.odr = odr;
    sensor_config[0].cfg.acc.range = accel_range;
    sensor_config[0].cfg.acc.bwp = CONFIG_MT07_IMU_ACCEL_FILTER_REG;
    sensor_config[0].cfg.acc.filter_perf = BMI2_PERF_OPT_MODE;
    sensor_config[1].cfg.gyr.odr = odr;
    sensor_config[1].cfg.gyr.range = gyro_range;
    sensor_config[1].cfg.gyr.bwp = CONFIG_MT07_IMU_GYRO_FILTER_REG;
    sensor_config[1].cfg.gyr.noise_perf = BMI2_PERF_OPT_MODE;
    sensor_config[1].cfg.gyr.filter_perf = BMI2_PERF_OPT_MODE;

    if (check_bmi270_result(bmi2_set_sensor_config(sensor_config, 2, &imu),
                            "configuration write") != ESP_OK) {
        return ESP_FAIL;
    }

    uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
    if (check_bmi270_result(bmi2_sensor_enable(sensors, 2, &imu),
                            "sensor enable") != ESP_OK) {
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "BMI270 ODR %d Hz, +/- %d g and +/- %d dps",
             CONFIG_MT07_IMU_ODR_HZ, BMI270_ACCEL_RANGE_G, BMI270_GYRO_RANGE_DPS);
    if (print_csv_header) {
        printf("t_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps\n");
        fflush(stdout);
    }

    struct bmi2_sens_data sensor_data = {0};
#ifdef BMI270_USE_DRDY
    esp_err_t err = start_drdy(&imu);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "INT1 setup failed: %s", esp_err_to_name(err));
        bmi2_sensor_disable(sensors, 2, &imu);
        return err;
    }
    ESP_LOGI(TAG, "BMI270 DRDY on GPIO%d", CONFIG_MT07_PIN_IMU_INT1);
    // GPS and telemetry use esp_log_timestamp(). Align epochs once so
    // only timer edge differences contribute to the EKF integration step.
    const uint32_t epoch_offset_ms = esp_log_timestamp() - (uint32_t)(esp_timer_get_time() / 1000);
#else
    const TickType_t requested_period = configTICK_RATE_HZ / CONFIG_MT07_IMU_ODR_HZ;
    const TickType_t period = requested_period ? requested_period : 1;
    TickType_t next_poll = xTaskGetTickCount();
#endif
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
    uint32_t reads = 0, errors = 0;
    uint32_t last_report_ms = esp_log_timestamp();
#endif
    while (!stop_requested || !stop_requested()) {
#ifdef BMI270_USE_DRDY
        uint32_t timestamp_ms = 0;
        int8_t result = read_drdy(&imu, &sensor_data, &timestamp_ms);
        timestamp_ms += epoch_offset_ms;
#else
        int8_t result = bmi2_get_sensor_data(&sensor_data, &imu);
        const uint32_t timestamp_ms = esp_log_timestamp();
#endif
        if (result != BMI2_OK) {
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
            ++errors;
#endif
            ESP_LOGE(TAG, "BMI270 data read failed (code %d)", result);
        } else if ((sensor_data.status & BMI2_DRDY_ACC) &&
                   (sensor_data.status & BMI2_DRDY_GYR)) {
            const bmi270_sample_t sample = {
                .timestamp_ms = timestamp_ms,
                .accel = {sensor_data.acc.x, sensor_data.acc.y, sensor_data.acc.z},
                .gyro = {sensor_data.gyr.x, sensor_data.gyr.y, sensor_data.gyr.z},
            };
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
            ++reads;
#endif
            on_sample(&sample);
        }
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
        const uint32_t now_ms = esp_log_timestamp();
        if (now_ms - last_report_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
            ESP_LOGI(TAG, "IMU over %" PRIu32 " ms: %" PRIu32 " samples, %" PRIu32 " read errors",
                     now_ms - last_report_ms, reads, errors);
            last_report_ms = now_ms;
            reads = errors = 0;
        }
#endif
#ifndef BMI270_USE_DRDY
        if (xTaskDelayUntil(&next_poll, period) == pdFALSE) {
            // Avoid a burst of catch-up polls when a consumer stalls.
            vTaskDelay(1);
            next_poll = xTaskGetTickCount();
        }
#endif
    }

#ifdef BMI270_USE_DRDY
    // The same task performs CRT/FOC only after this stream returns.
    gpio_intr_disable(CONFIG_MT07_PIN_IMU_INT1);
    err = gpio_isr_handler_remove(CONFIG_MT07_PIN_IMU_INT1);
    ulTaskNotifyTake(pdTRUE, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "INT1 removal failed: %s", esp_err_to_name(err));
        return err;
    }
#endif
    check_bmi270_result(bmi2_sensor_disable(sensors, 2, &imu), "sensor disable");
    return ESP_OK;
}

esp_err_t bmi270_stream_samples(bool (*stop_requested)(void),
                                void (*on_sample)(const bmi270_sample_t *)) {
    return stream_samples(stop_requested, on_sample, false, NULL, NULL);
}

esp_err_t bmi270_stream_trimmed_samples(bool (*stop_requested)(void),
                                       void (*on_sample)(const bmi270_sample_t *),
                                       const bmi270_gyro_trim_t *trim) {
    return stream_samples(stop_requested, on_sample, false, trim, NULL);
}

esp_err_t bmi270_stream_calibrated_samples(bool (*stop_requested)(void),
                                          void (*on_sample)(const bmi270_sample_t *),
                                          const bmi270_gyro_trim_t *trim,
                                          const bmi270_foc_trim_t *foc) {
    return stream_samples(stop_requested, on_sample, false, trim, foc);
}

esp_err_t bmi270_start_stream(bool (*stop_requested)(void)) {
    return stream_samples(stop_requested, print_sample, true, NULL, NULL);
}
