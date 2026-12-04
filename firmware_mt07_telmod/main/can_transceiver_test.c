#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"

#include "can_transceiver_test.h"

static const char *TAG = "CAN_TEST";

#define CAN_TX_GPIO GPIO_NUM_4
#define CAN_RX_GPIO GPIO_NUM_5

/**
 * @brief Run a single-node TWAI self-test transmission.
 *
 * Creates and enables the on-chip TWAI node in self-test mode, then attempts
 * to transmit a fixed test frame without requiring an external CAN ACK.
 */
void can_transceiver_self_test(void) {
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
