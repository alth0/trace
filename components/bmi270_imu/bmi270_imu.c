/**
 * @file bmi270_imu.c
 * @brief BMI270 SPI setup, register access, and motion-data streaming.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/spi_master.h"
#include "sdkconfig.h"
#include "bmi2.h"
#include "bmi270.h"
#include "bmi270_imu.h"
#include "bmi270_scale.h"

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
static esp_err_t initialize_imu(struct bmi2_dev *imu, const bmi270_gyro_trim_t *trim) {
    if (check_bmi270_result(bmi270_init(imu), "initialization") != ESP_OK) {
        return ESP_FAIL;
    }
    if (trim) {
        return check_bmi270_result(restore_gyro_trim(imu, trim), "restore gyro trim");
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
    esp_err_t err = initialize_imu(&imu, &measured);
    if (err == ESP_OK) {
        *trim = measured;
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

/**
 * @brief Run the BMI270 sampling loop for either hardware-test output.
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each complete motion sample.
 * @param print_csv_header True to print the serial plotter's column names.
 * @return ESP_OK when stopped, or an initialization error.
 */
static esp_err_t stream_samples(bool (*stop_requested)(void),
                                void (*on_sample)(const bmi270_sample_t *),
                                bool print_csv_header, const bmi270_gyro_trim_t *trim) {
    if (!imu_spi_ready) {
        ESP_LOGE(TAG, "Cannot start streaming before BMI270 SPI initialization");
        return ESP_ERR_INVALID_STATE;
    }

    struct bmi2_dev imu = imu_device();

    if (initialize_imu(&imu, trim) != ESP_OK) {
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
    const TickType_t requested_period = configTICK_RATE_HZ / CONFIG_MT07_IMU_ODR_HZ;
    const TickType_t period = requested_period ? requested_period : 1;
    TickType_t next_poll = xTaskGetTickCount();
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
    uint32_t reads = 0, errors = 0;
    uint32_t last_report_ms = esp_log_timestamp();
#endif
    while (!stop_requested || !stop_requested()) {
        int8_t result = bmi2_get_sensor_data(&sensor_data, &imu);
        if (result != BMI2_OK) {
#ifdef CONFIG_MT07_DIAG_IMU_VERBOSE
            ++errors;
#endif
            ESP_LOGE(TAG, "BMI270 data read failed (code %d)", result);
        } else if ((sensor_data.status & BMI2_DRDY_ACC) &&
                   (sensor_data.status & BMI2_DRDY_GYR)) {
            const bmi270_sample_t sample = {
                .timestamp_ms = esp_log_timestamp(),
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
        if (xTaskDelayUntil(&next_poll, period) == pdFALSE) {
            // Avoid a burst of catch-up polls when a consumer stalls.
            vTaskDelay(1);
            next_poll = xTaskGetTickCount();
        }
    }

    check_bmi270_result(bmi2_sensor_disable(sensors, 2, &imu), "sensor disable");
    return ESP_OK;
}

esp_err_t bmi270_stream_samples(bool (*stop_requested)(void),
                                void (*on_sample)(const bmi270_sample_t *)) {
    return stream_samples(stop_requested, on_sample, false, NULL);
}

esp_err_t bmi270_stream_trimmed_samples(bool (*stop_requested)(void),
                                       void (*on_sample)(const bmi270_sample_t *),
                                       const bmi270_gyro_trim_t *trim) {
    return stream_samples(stop_requested, on_sample, false, trim);
}

esp_err_t bmi270_start_stream(bool (*stop_requested)(void)) {
    return stream_samples(stop_requested, print_sample, true, NULL);
}
