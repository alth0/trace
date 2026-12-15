#include "engine_can.h"

#include "ble_telemetry.h"
#include "can_twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "sdkconfig.h"

#define ENGINE_CAN_ID 0x27C

static const char *TAG = "ENGINE_CAN";

static bool receive_engine_frame(twai_node_handle_t node, const twai_rx_done_event_data_t *event,
                                 void *context) {
    (void)event;
    (void)context;
    uint8_t bytes[8];
    twai_frame_t frame = {.buffer = bytes, .buffer_len = sizeof(bytes)};
    if (twai_node_receive_from_isr(node, &frame) != ESP_OK || frame.header.ide ||
        frame.header.rtr || frame.header.fdf || frame.header.id != ENGINE_CAN_ID ||
        frame.header.dlc < 5) {
        return false;
    }

    const unsigned raw_rpm = ((unsigned)bytes[0] << 8) | bytes[1];
    const uint8_t gear = bytes[4] & 0x0F;
    const ble_engine_sample_t sample = {
        .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000),
        .rpm = (uint16_t)((raw_rpm + 1) / 3), // One third of an RPM per raw count.
        .gear = gear <= 6 ? gear : BLE_ENGINE_GEAR_UNKNOWN,
        .valid = true,
    };
    return ble_telemetry_submit_engine_from_isr(&sample);
}

esp_err_t engine_can_start(void) {
    const twai_onchip_node_config_t config = {
        .bit_timing = {.bitrate = CONFIG_MT07_CAN_BITRATE_KBPS * 1000},
        .tx_queue_depth = 1,
        .flags = {.enable_listen_only = true, .no_receive_rtr = true},
    };
    twai_node_handle_t node = NULL;
    esp_err_t err = can_twai_new_node(config, &node);
    if (err != ESP_OK) {
        return err;
    }

    const twai_mask_filter_config_t filter = {
        .id = ENGINE_CAN_ID,
        .mask = TWAI_STD_ID_MASK,
        .is_ext = false,
    };
    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_engine_frame};
    err = twai_node_config_mask_filter(node, 0, &filter);
    if (err == ESP_OK) {
        err = twai_node_register_event_callbacks(node, &callbacks, NULL);
    }
    if (err == ESP_OK) {
        err = twai_node_enable(node);
    }
    if (err != ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(twai_node_delete(node));
        return err;
    }
    ESP_LOGI(TAG, "Listening for standard CAN ID 0x%03X at %d kbit/s",
             ENGINE_CAN_ID, CONFIG_MT07_CAN_BITRATE_KBPS);
    return ESP_OK;
}
