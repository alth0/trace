/**
 * @file can_transceiver_test.c
 * @brief TWAI single-node self-test for the CAN transceiver.
 */

#include "esp_log.h"
#include "esp_err.h"
#include "esp_twai.h"

#include "can_transceiver_test.h"
#include "can_twai.h"
#include "sdkconfig.h"

#ifdef CONFIG_MT07_CAN_SELF_TEST
static const char *TAG = "CAN_TEST";
#endif

esp_err_t can_transceiver_self_test(void) {
#ifdef CONFIG_MT07_CAN_SELF_TEST
    ESP_LOGI(TAG, "--- Initializing TWAI (CAN) for SN65HVD230 ---");

    twai_node_handle_t node_hdl = NULL;

    const twai_onchip_node_config_t node_config = {
        .bit_timing = {
            .bitrate = CONFIG_MT07_CAN_BITRATE_KBPS * 1000
        },
        .tx_queue_depth = 5,
        .flags = {
            // Enables single-node testing without requiring an external CAN ACK.
            // Set to 0 when connecting to a live CAN bus with another node.
            .enable_self_test = 1,
        },
    };

    esp_err_t ret = can_twai_new_node(node_config, &node_hdl);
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

    static uint8_t payload[] = {0xDE, 0xAD, 0xBE, 0xEF};
    static twai_frame_t tx_frame = {
        .header = {
            .id = CONFIG_MT07_CAN_SELF_TEST_ID,
        },
        .buffer = payload,
        .buffer_len = sizeof(payload),
    };

    ret = twai_node_transmit(node_hdl, &tx_frame, CONFIG_MT07_CAN_FRAME_TIMEOUT_MS);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "CAN test frame queued (ID: 0x%03X)", CONFIG_MT07_CAN_SELF_TEST_ID);
    } else {
        ESP_LOGE(TAG, "Failed to transmit CAN frame: %s", esp_err_to_name(ret));
    }
    return ret;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
