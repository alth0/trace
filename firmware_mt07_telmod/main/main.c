/**
 * @file main.c
 * @brief Runs board hardware checks, then streams BMI270 motion data on FUNC.
 *
 * The startup checks run in sequence. After they finish, the firmware waits
 * for the active-low FUNC button before initializing the accelerometer and
 * gyroscope for continuous logging.
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "bmi2.h"
#include "bmi270.h"

/** Logging tag shared by the hardware test and IMU streaming messages. */
static const char *TAG = "HW_TEST";

/** SPI device handle shared by the BMI270 test and motion-data driver. */
static spi_device_handle_t imu_spi;

/** @name BMI270 SPI pins
 * Pin assignments from the board schematic.
 * @{
 */
#define PIN_NUM_MOSI    11
#define PIN_NUM_CLK     12
#define PIN_NUM_MISO    13
#define PIN_NUM_CS      10
#define PIN_NUM_INT1    9
/** @} */

/** @name CAN and FUNC button pins
 * @{
 */
#define CAN_TX_GPIO     GPIO_NUM_4
#define CAN_RX_GPIO     GPIO_NUM_5
#define FUNC_BUTTON_GPIO GPIO_NUM_14
/** @} */

/** @name BMI270 SPI transfer limits
 * @{
 */
#define BMI270_REG_CHIP_ID  0x00
#define BMI270_EXPECTED_ID  0x24
#define BMI270_SPI_BURST_SIZE 32
#define BMI270_SPI_MAX_TRANSFER (BMI270_SPI_BURST_SIZE + 2)
/** @} */

/**
 * @brief Initialize the BMI270 SPI connection and read its chip ID.
 *
 * The chip ID read verifies communication and leaves the SPI device available
 * for subsequent sensor initialization.
 */
void test_bmi270_imu(void) {
    ESP_LOGI(TAG, "--- Initializing SPI for BMI270 ---");

    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_NUM_MISO,
        .mosi_io_num = PIN_NUM_MOSI,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BMI270_SPI_MAX_TRANSFER,
    };

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 1000 * 1000, // 1 MHz safe test speed
        .mode = 0,                         // SPI Mode 0 (or 3)
        .spics_io_num = PIN_NUM_CS,
        .queue_size = 1,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &imu_spi));

    // Dummy read to switch BMI270 from I2C mode to SPI mode on CSB rising edge
    uint8_t dummy_tx[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t dummy_rx[3] = {0};
    spi_transaction_t t_dummy = {
        .length = 24,
        .tx_buffer = dummy_tx,
        .rx_buffer = dummy_rx,
    };
    spi_device_transmit(imu_spi, &t_dummy);
    vTaskDelay(pdMS_TO_TICKS(10));

    // Actual CHIP_ID read: [Reg Address + Read Bit (0x80), Dummy Byte, Data Byte]
    uint8_t tx_data[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t rx_data[3] = {0};

    spi_transaction_t t = {
        .length = 24, // 3 bytes = 24 bits
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };

    esp_err_t ret = spi_device_transmit(imu_spi, &t);
    if (ret == ESP_OK) {
        uint8_t chip_id = rx_data[2]; // Byte 0 = addr, Byte 1 = dummy, Byte 2 = CHIP_ID
        if (chip_id == BMI270_EXPECTED_ID) {
            ESP_LOGI(TAG, "BMI270 SUCCESS! Chip ID read: 0x%02X", chip_id);
        } else {
            ESP_LOGE(TAG, "BMI270 ERROR! Expected 0x24, but read: 0x%02X", chip_id);
        }
    } else {
        ESP_LOGE(TAG, "SPI Transmit failed: %s", esp_err_to_name(ret));
    }
}

/**
 * @brief Read one or more BMI270 registers over SPI.
 *
 * The callback adds the SPI read bit and skips the BMI270's dummy byte before
 * copying the requested register data to @p data.
 *
 * @param reg_addr First register address to read.
 * @param data Destination buffer for the received register bytes.
 * @param len Number of bytes to read; must not exceed
 *            @ref BMI270_SPI_BURST_SIZE.
 * @param intf_ptr Pointer to the SPI device handle supplied to the BMI2 API.
 * @return BMI2_OK on success, or a BMI2 error code on failure.
 */
static BMI2_INTF_RETURN_TYPE bmi270_spi_read(uint8_t reg_addr, uint8_t *data,
                                             uint32_t len, void *intf_ptr) {
    spi_device_handle_t spi = *(spi_device_handle_t *)intf_ptr;
    if (len > BMI270_SPI_BURST_SIZE) {
        return BMI2_E_INVALID_INPUT;
    }

    uint8_t tx_data[BMI270_SPI_MAX_TRANSFER] = {0};
    uint8_t rx_data[BMI270_SPI_MAX_TRANSFER] = {0};
    tx_data[0] = reg_addr | 0x80;

    spi_transaction_t transaction = {
        .length = (len + 2) * 8,
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };
    if (spi_device_transmit(spi, &transaction) != ESP_OK) {
        return BMI2_E_COM_FAIL;
    }

    memcpy(data, &rx_data[2], len);
    return BMI2_OK;
}

/**
 * @brief Write one or more BMI270 registers over SPI.
 *
 * @param reg_addr First register address to write.
 * @param data Source buffer containing the bytes to write.
 * @param len Number of bytes to write; must not exceed
 *            @ref BMI270_SPI_BURST_SIZE.
 * @param intf_ptr Pointer to the SPI device handle supplied to the BMI2 API.
 * @return BMI2_OK on success, or a BMI2 error code on failure.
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
    esp_rom_delay_us(period);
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

/**
 * @brief Initialize and configure BMI270 accel/gyro streaming.
 *
 * Configures both sensors for 100 Hz, enables them, and continuously logs
 * acceleration in g and angular rate in degrees per second.
 *
 * @return ESP_FAIL if initialization or configuration fails. On success, this
 *         function does not return because it owns the streaming loop.
 */
static esp_err_t initialize_bmi270(void) {
    struct bmi2_dev imu = {0};
    imu.intf = BMI2_SPI_INTF;
    imu.read = bmi270_spi_read;
    imu.write = bmi270_spi_write;
    imu.delay_us = bmi270_delay_us;
    imu.intf_ptr = &imu_spi;
    imu.read_write_len = BMI270_SPI_BURST_SIZE;

    ESP_LOGI(TAG, "Loading BMI270 configuration and enabling accelerometer/gyroscope");
    if (check_bmi270_result(bmi270_init(&imu), "initialization") != ESP_OK) {
        return ESP_FAIL;
    }

    struct bmi2_sens_config sensor_config[2] = {0};
    sensor_config[0].type = BMI2_ACCEL;
    sensor_config[1].type = BMI2_GYRO;
    if (check_bmi270_result(bmi2_get_sensor_config(sensor_config, 2, &imu),
                            "configuration read") != ESP_OK) {
        return ESP_FAIL;
    }

    sensor_config[0].cfg.acc.odr = BMI2_ACC_ODR_100HZ;
    sensor_config[0].cfg.acc.range = BMI2_ACC_RANGE_4G;
    sensor_config[0].cfg.acc.bwp = BMI2_ACC_NORMAL_AVG4;
    sensor_config[0].cfg.acc.filter_perf = BMI2_PERF_OPT_MODE;
    sensor_config[1].cfg.gyr.odr = BMI2_GYR_ODR_100HZ;
    sensor_config[1].cfg.gyr.range = BMI2_GYR_RANGE_1000;
    sensor_config[1].cfg.gyr.bwp = BMI2_GYR_OSR4_MODE;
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

    ESP_LOGI(TAG, "BMI270 motion streaming started at 100 Hz");
    struct bmi2_sens_data sensor_data = {0};
    const float accel_scale = 4.0f / 32768.0f;
    const float gyro_scale = 1000.0f / 32768.0f;
    while (1) {
        int8_t result = bmi2_get_sensor_data(&sensor_data, &imu);
        if (result != BMI2_OK) {
            ESP_LOGE(TAG, "BMI270 data read failed (code %d)", result);
        } else if ((sensor_data.status & BMI2_DRDY_ACC) &&
                   (sensor_data.status & BMI2_DRDY_GYR)) {
            ESP_LOGI(TAG, "acc[g]=(%.3f, %.3f, %.3f) gyro[dps]=(%.2f, %.2f, %.2f)",
                     sensor_data.acc.x * accel_scale,
                     sensor_data.acc.y * accel_scale,
                     sensor_data.acc.z * accel_scale,
                     sensor_data.gyr.x * gyro_scale,
                     sensor_data.gyr.y * gyro_scale,
                     sensor_data.gyr.z * gyro_scale);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/**
 * @brief Run a single-node TWAI self-test transmission.
 *
 * Creates and enables the on-chip TWAI node in self-test mode, then attempts
 * to transmit a fixed test frame without requiring an external CAN ACK.
 */
void test_can_transceiver(void) {
    ESP_LOGI(TAG, "--- Initializing TWAI (CAN) for SN65HVD230 ---");

    twai_node_handle_t node_hdl = NULL;

    twai_onchip_node_config_t node_config = {
        .io_cfg = {
            .tx = CAN_TX_GPIO,
            .rx = CAN_RX_GPIO,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .bit_timing = {
            .bitrate = 500000, // 500 kbps
        },
        .tx_queue_depth = 5,
        .flags = {
            // Enables single-node testing without requiring an external CAN ACK.
            // Set to 0 when connecting to a live CAN bus with another node.
            .enable_self_test = 1,
        },
    };

    ESP_ERROR_CHECK(twai_new_node_onchip(&node_config, &node_hdl));
    ESP_ERROR_CHECK(twai_node_enable(node_hdl));
    ESP_LOGI(TAG, "TWAI Node created and enabled");

    uint8_t payload[] = {0xDE, 0xAD, 0xBE, 0xEF};
    twai_frame_t tx_frame = {
        .header = {
            .id = 0x123,
        },
        .buffer = payload,
        .buffer_len = sizeof(payload),
    };

    if (twai_node_transmit(node_hdl, &tx_frame, 1000) == ESP_OK) {
        ESP_LOGI(TAG, "CAN Test Frame Transmitted (ID: 0x123)");
    } else {
        ESP_LOGE(TAG, "Failed to transmit CAN frame");
    }
}

/**
 * @brief Run startup hardware checks and wait for FUNC to start IMU streaming.
 *
 * The BMI270 chip-ID check and CAN self-test run first. GPIO14 is then treated
 * as an active-low input with a short debounce delay; pressing FUNC starts
 * sensor initialization and continuous motion-data logging.
 */
void app_main(void) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Wait for power rails (3V3_ESP & 3V3_IMU) to stabilize
    
    test_bmi270_imu();
    test_can_transceiver();

    const gpio_config_t func_button_config = {
        .pin_bit_mask = 1ULL << FUNC_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&func_button_config));
    ESP_LOGI(TAG, "Press FUNC on GPIO14 to start BMI270 motion streaming");

    while (1) {
        while (gpio_get_level(FUNC_BUTTON_GPIO) != 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        vTaskDelay(pdMS_TO_TICKS(30));
        if (gpio_get_level(FUNC_BUTTON_GPIO) == 0) {
            break;
        }
    }

    ESP_ERROR_CHECK(initialize_bmi270());
}
