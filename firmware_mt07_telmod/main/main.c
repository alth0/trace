#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"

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

    // Dummy read to switch BMI270 from I2C mode to SPI mode on CSB rising edge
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
    uint8_t tx_data[3] = {BMI270_REG_CHIP_ID | 0x80, 0x00, 0x00};
    uint8_t rx_data[3] = {0};

    spi_transaction_t t = {
        .length = 24, // 3 bytes = 24 bits
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };

    esp_err_t ret = spi_device_transmit(spi, &t);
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

// --- 2. CAN Transceiver Test Function (New esp_twai API) ---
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

void app_main(void) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Wait for power rails (3V3_ESP & 3V3_IMU) to stabilize
    
    test_bmi270_imu();
    test_can_transceiver();

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
