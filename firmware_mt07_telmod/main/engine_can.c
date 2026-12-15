#include "engine_can.h"

#include "ble_telemetry.h"
#include "can_twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define ENGINE_CAN_ID 0x27C
#define ENGINE_CAN_TIMEOUT_MS 500
#define ENGINE_PUBLISH_INTERVAL_MS 100

static const char *TAG = "ENGINE_CAN";

static uint32_t uptime_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool receive_engine_frame(twai_node_handle_t node, const twai_rx_done_event_data_t *event,
                                 void *context) {
    (void)event;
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
        .timestamp_ms = uptime_ms(),
        .rpm = (uint16_t)((raw_rpm + 1) / 3), // One third of an RPM per raw count.
        .gear = gear <= 6 ? gear : BLE_ENGINE_GEAR_UNKNOWN,
        .valid = true,
    };
    BaseType_t woken = pdFALSE;
    xQueueOverwriteFromISR((QueueHandle_t)context, &sample, &woken);
    return woken == pdTRUE;
}

static esp_err_t start_receiver(QueueHandle_t samples) {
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
        err = twai_node_register_event_callbacks(node, &callbacks, samples);
    }
    if (err == ESP_OK) {
        err = twai_node_enable(node);
    }
    if (err != ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(twai_node_delete(node));
    }
    return err;
}

void engine_can_run(void *arg) {
    (void)arg;
    QueueHandle_t samples = xQueueCreate(1, sizeof(ble_engine_sample_t));
    const esp_err_t err = samples ? start_receiver(samples) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        if (samples) {
            vQueueDelete(samples);
        }
        ESP_LOGW(TAG, "Engine telemetry unavailable (%s)", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Listening for standard CAN ID 0x%03X at %d kbit/s",
             ENGINE_CAN_ID, CONFIG_MT07_CAN_BITRATE_KBPS);

    ble_engine_sample_t sample = {
        .timestamp_ms = uptime_ms(),
        .gear = BLE_ENGINE_GEAR_UNKNOWN,
    };
    ble_telemetry_submit_engine(&sample);
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t interval = pdMS_TO_TICKS(ENGINE_PUBLISH_INTERVAL_MS);
    for (;;) {
        vTaskDelayUntil(&last_wake, interval ? interval : 1);
        bool updated = xQueueReceive(samples, &sample, 0) == pdTRUE;
        const uint32_t now = uptime_ms();
        if (sample.valid && now - sample.timestamp_ms >= ENGINE_CAN_TIMEOUT_MS) {
            sample = (ble_engine_sample_t){
                .timestamp_ms = now,
                .gear = BLE_ENGINE_GEAR_UNKNOWN,
            };
            updated = true;
        }
        if (updated) {
            ble_telemetry_submit_engine(&sample);
        }
    }
}
