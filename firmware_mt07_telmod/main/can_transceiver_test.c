/**
 * @file can_transceiver_test.c
 * @brief TWAI single-node self-test for the CAN transceiver.
 */

#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"

#include "can_transceiver_test.h"

/** Logging tag for CAN self-test messages. */
static const char *TAG = "CAN_TEST";

/** @name TWAI GPIO assignments
 * Board pins used by the self-test node.
 * @{
 */
/** GPIO number connected to CAN TX. */
#define CAN_TX_GPIO GPIO_NUM_4
/** GPIO number connected to CAN RX. */
#define CAN_RX_GPIO GPIO_NUM_5
/** @} */

/**
 * @brief Run a single-node TWAI self-test transmission.
 *
 * Creates and enables the on-chip TWAI node at 500 kbps in self-test mode,
 * then transmits a four-byte test frame with ID 0x123 without requiring an
 * external CAN acknowledgement.
 *
 * @return ESP_OK if the test frame is transmitted, or the ESP-IDF error from
 *         node creation, enablement, or transmission.
 */
esp_err_t can_transceiver_self_test(void) {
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

    esp_err_t ret = twai_new_node_onchip(&node_config, &node_hdl);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TWAI node creation failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = twai_node_enable(node_hdl);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TWAI node enable failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "TWAI Node created and enabled");

    uint8_t payload[] = {0xDE, 0xAD, 0xBE, 0xEF};
    twai_frame_t tx_frame = {
        .header = {
            .id = 0x123,
        },
        .buffer = payload,
        .buffer_len = sizeof(payload),
    };

    ret = twai_node_transmit(node_hdl, &tx_frame, 1000);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "CAN Test Frame Transmitted (ID: 0x123)");
    } else {
        ESP_LOGE(TAG, "Failed to transmit CAN frame: %s", esp_err_to_name(ret));
    }
    return ret;
}
