#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/twai.h"

static const char *TAG = "HW_TEST";

// --- Pin Definitions from Schematic ---
// BMI270 SPI Pins
#define PIN_NUM_MOSI    11
#define PIN_NUM_CLK     12
#define PIN_NUM_MISO    13
#define PIN_NUM_CS      10
#define PIN_NUM_INT1    9

// SN65HVD230 CAN (TWAI) Pins
#define CAN_TX_GPIO     GPIO_NUM_4
#define CAN_RX_GPIO     GPIO_NUM_5

// BMI270 Registers
#define BMI270_REG_CHIP_ID  0x00
#define BMI270_EXPECTED_ID  0x24

// --- 1. BMI270 SPI Test Function ---
void test_bmi270_imu(void) {
    ESP_LOGI(TAG, "--- Initializing SPI for BMI270 ---");

    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_NUM_MISO,
        .mosi_io_num = PIN_NUM_MOSI,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 32,
    };

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 1000 * 1000, // 1 MHz safe test speed
        .mode = 0,                         // SPI Mode 0 (or 3)
        .spics_io_num = PIN_NUM_CS,
        .queue_size = 1,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    spi_device_handle_t spi;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &spi));

    // Note: BMI270 boots in I2C mode and switches to SPI on the first CSB rising edge.
    // Perform a dummy read first to switch interface to SPI.
    uint8_t dummy_tx[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t dummy_rx[3] = {0};
    spi_transaction_t t_dummy = {
        .length = 24,
        .tx_buffer = dummy_tx,
        .rx_buffer = dummy_rx,
    };
    spi_device_transmit(spi, &t_dummy);
    vTaskDelay(pdMS_TO_TICKS(10));

    // Actual CHIP_ID read: [Reg Address + Read Bit (0x80), Dummy Byte, Data Byte]
    // BMI270 SPI reads require 1 dummy byte after the address!
    uint8_t tx_data[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t rx_data[3] = {0};

    spi_transaction_t t = {
        .length = 24, // 3 bytes = 24 bits
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };

    esp_err_t ret = spi_device_transmit(spi, &t);
    if (ret == ESP_OK) {
        uint8_t chip_id = rx_data[2];
        if (chip_id == BMI270_EXPECTED_ID) {
            ESP_LOGI(TAG, "BMI270 SUCCESS! Chip ID read: 0x%02X", chip_id);
        } else {
            ESP_LOGE(TAG, "BMI270 ERROR! Expected 0x24, but read: 0x%02X", chip_id);
        }
    } else {
        ESP_LOGE(TAG, "SPI Transmit failed: %s", esp_err_to_name(ret));
    }
}

// --- 2. CAN Transceiver Test Function ---
void test_can_transceiver(void) {
    ESP_LOGI(TAG, "--- Initializing TWAI (CAN) for SN65HVD230 ---");

    // Note: If testing without an external CAN node/ACK, change TWAI_MODE_NORMAL 
    // to TWAI_MODE_NO_ACK so the controller doesn't throw a bus error waiting for an ACK.
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_GPIO, CAN_RX_GPIO, TWAI_MODE_NO_ACK);
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        ESP_LOGI(TAG, "TWAI Driver installed");
    } else {
        ESP_LOGE(TAG, "Failed to install TWAI driver");
        return;
    }

    if (twai_start() == ESP_OK) {
        ESP_LOGI(TAG, "TWAI Driver started");
    } else {
        ESP_LOGE(TAG, "Failed to start TWAI driver");
        return;
    }

    // Prepare a test message
    twai_message_t message = {
        .identifier = 0x123,
        .data_length_code = 4,
        .data = {0xDE, 0xAD, 0xBE, 0xEF},
    };

    // Transmit test message
    if (twai_transmit(&message, pdMS_TO_TICKS(1000)) == ESP_OK) {
        ESP_LOGI(TAG, "CAN Test Frame Transmitted (ID: 0x123)");
    } else {
        ESP_LOGE(TAG, "Failed to queue CAN message for transmission");
    }
}

void app_main(void) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Wait for power rails (3V3_ESP & 3V3_IMU) to stabilize
    
    test_bmi270_imu();
    test_can_transceiver();

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
