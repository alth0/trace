#include "engine_can.h"
#include <stdatomic.h>

#include "ble_telemetry.h"
#include "can_twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "sdkconfig.h"
#include "vehicle_can_decode.h"
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
#include "freertos/FreeRTOS.h"
#include "vehicle_velocity.h"

static portMUX_TYPE wheel_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
    uint32_t ms;
    uint16_t raw;
    bool pending;
} wheels[2];

unsigned engine_can_take_wheels(uint16_t raw[2]) {
    unsigned mask = 0;
    portENTER_CRITICAL(&wheel_lock);
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    for (unsigned i = 0; i < 2; ++i) {
        // Discard pre-calibration samples and never replay a held CAN value.
        if (wheels[i].pending && now - wheels[i].ms <= 25) {
            raw[i] = wheels[i].raw;
            mask |= 1u << i;
        }
        wheels[i].pending = false;
    }
    portEXIT_CRITICAL(&wheel_lock);
    return mask;
}
#endif

static const char *TAG = "ENGINE_CAN";
/** Only the CAN receive ISR modifies this snapshot; BLE receives copies. */
static vehicle_can_sample_t latest;
static atomic_uint last_frame_ms;

uint32_t engine_can_last_frame_ms(void) {
    return atomic_load_explicit(&last_frame_ms, memory_order_relaxed);
}

static bool receive_engine_frame(twai_node_handle_t node, const twai_rx_done_event_data_t *event,
                                 void *context) {
    (void)event;
    (void)context;
    uint8_t bytes[8];
    twai_frame_t frame = {.buffer = bytes, .buffer_len = sizeof(bytes)};
    if (twai_node_receive_from_isr(node, &frame) != ESP_OK || frame.header.ide ||
        frame.header.rtr || frame.header.fdf || frame.header.dlc > sizeof(bytes)) {
        return false;
    }
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (!vehicle_can_decode(&latest, frame.header.id, bytes, frame.header.dlc, now)) {
        return false;
    }
    atomic_store_explicit(&last_frame_ms, now, memory_order_relaxed);
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
    if (frame.header.id == 0x765 || frame.header.id == 0x756) {
        const bool front = frame.header.id == 0x765;
        const unsigned i = front ? VV_FRONT : VV_REAR;
        portENTER_CRITICAL_ISR(&wheel_lock);
        wheels[i].ms = now;
        wheels[i].raw = front ? latest.front_speed : latest.rear_speed;
        wheels[i].pending = true;
        portEXIT_CRITICAL_ISR(&wheel_lock);
    }
#endif
    return ble_telemetry_submit_vehicle_from_isr(&latest);
}

esp_err_t engine_can_start(void) {
    const twai_onchip_node_config_t config = {
        .bit_timing = {.bitrate = CONFIG_MT07_CAN_BITRATE_KBPS * 1000},
        .tx_queue_depth = 1,
        .flags = {
#ifdef CONFIG_MT07_CAN_MODE_LISTEN_ONLY
            .enable_listen_only = true,
#endif
            .no_receive_rtr = true,
        },
    };
    twai_node_handle_t node = NULL;
    esp_err_t err = can_twai_new_node(config, &node);
    if (err != ESP_OK) {
        return err;
    }

    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_engine_frame};
    // IDs span several filter ranges; reject unrelated IDs in the decoder.
    err = twai_node_register_event_callbacks(node, &callbacks, NULL);
    if (err == ESP_OK) {
        err = twai_node_enable(node);
    }
    if (err != ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(twai_node_delete(node));
        return err;
    }
    ESP_LOGI(TAG, "Receiving MT-07 vehicle CAN signals at %d kbit/s (%s)",
             CONFIG_MT07_CAN_BITRATE_KBPS,
             config.flags.enable_listen_only ? "listen-only" : "ACK enabled");
    return ESP_OK;
}
