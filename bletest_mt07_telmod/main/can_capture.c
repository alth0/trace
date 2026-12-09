/**
 * @file can_capture.c
 * @brief Queue Classic CAN frames with hardware in listen-only mode and batch them for BLE.
 */
#include "can_capture.h"
#include "can_twai.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"
#include "os/endian.h"
#include "sdkconfig.h"

#define CAN_DATA_BYTES 8       /**< Maximum Classic CAN payload size. */
#define CAN_BATCH_HEADER 4     /**< Size of the drop counter in a batch. */
#define CAN_RECORD_BYTES 21    /**< Size of one encoded CAN record. */
#define CAN_MAX_BATCH 10       /**< Maximum number of frames per notification. */
#define CAN_BATCHES_PER_TICK 2 /**< Maximum notifications per publish event. */
#define CAN_MIN_MTU (3 + CAN_BATCH_HEADER + CAN_RECORD_BYTES) /**< ATT overhead plus one frame. */
#define CAN_EXTENDED_ID UINT32_C(0x80000000) /**< Flag for a 29-bit identifier. */

/** One receive sample owned by the queue until it is transferred to NimBLE. */
typedef struct {
    uint64_t timestamp_us;       /**< Board uptime in microseconds. */
    uint32_t wire_id;            /**< Identifier with the extended flag in bit 31. */
    uint8_t length;              /**< Number of valid payload bytes. */
    uint8_t data[CAN_DATA_BYTES]; /**< Zero-padded Classic CAN payload. */
} can_sample_t;

/** The drop counter is shared by the TWAI ISR and the NimBLE host task. */
static portMUX_TYPE drops_lock = portMUX_INITIALIZER_UNLOCKED;
/** Total frames discarded because the queue was full. */
static uint32_t drops;
/** Receive queue written by the TWAI ISR. */
static QueueHandle_t samples;
/** Board CAN controller, enabled while a subscriber is listening. */
static twai_node_handle_t node;

// Subscription and batching state belong to the NimBLE host task.
/** Whether the CAN controller is actively capturing. */
static bool subscribed;
/** Connection receiving CAN notifications. */
static uint16_t subscriber;
/** Drop counter at the start of the active subscription. */
static uint32_t drop_baseline;
/** Drop count in the most recent successfully queued notification. */
static uint32_t reported_drops;
/** Number of encoded frames still waiting to be queued. */
static unsigned pending_frames;
/** Batch bytes retained for retry when NimBLE has no transmit buffers. */
static uint8_t pending[CAN_BATCH_HEADER + CAN_MAX_BATCH * CAN_RECORD_BYTES];

/**
 * @brief Read one frame in the TWAI interrupt and enqueue it for BLE.
 * @param handle CAN controller that received the frame.
 * @param event Driver receive event.
 * @param context Unused callback argument.
 * @return True when a higher-priority task was woken.
 */
static bool receive_frame(twai_node_handle_t handle, const twai_rx_done_event_data_t *event,
                          void *context) {
    (void)event;
    (void)context;
    can_sample_t sample = {.timestamp_us = (uint64_t)esp_timer_get_time()};
    twai_frame_t frame = {.buffer = sample.data, .buffer_len = sizeof(sample.data)};
    if (twai_node_receive_from_isr(handle, &frame) != ESP_OK || frame.header.rtr) {
        return false;
    }
    sample.wire_id = frame.header.id | (frame.header.ide ? CAN_EXTENDED_ID : 0);
    sample.length = frame.header.dlc > CAN_DATA_BYTES ? CAN_DATA_BYTES : frame.header.dlc;
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(samples, &sample, &woken) != pdTRUE) {
        portENTER_CRITICAL_ISR(&drops_lock);
        ++drops;
        portEXIT_CRITICAL_ISR(&drops_lock);
    }
    return woken == pdTRUE;
}

esp_err_t can_capture_init(void) {
    const twai_onchip_node_config_t config = {
        .bit_timing = {.bitrate = CONFIG_MT07_CAN_BITRATE_KBPS * 1000},
        .tx_queue_depth = 1,
        .fail_retry_cnt = 0,
        .flags = {
#ifdef CONFIG_MT07_CAN_MODE_LISTEN_ONLY
            .enable_listen_only = true,
#endif
            .no_receive_rtr = true,
        },
    };
    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_frame};
    samples = xQueueCreate(CONFIG_MT07_CAN_RX_QUEUE_DEPTH, sizeof(can_sample_t));
    if (samples == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = can_twai_new_node(config, &node);
    if (err == ESP_OK) {
        err = twai_node_register_event_callbacks(node, &callbacks, NULL);
    }
    return err;
}

void can_capture_stop(void) {
    if (subscribed) {
        subscribed = false;
        ESP_ERROR_CHECK_WITHOUT_ABORT(twai_node_disable(node));
    }
}

void can_capture_subscribe(uint16_t connection, bool enabled) {
    if (!enabled) {
        if (subscriber == connection) {
            can_capture_stop();
        }
        return;
    }
    if (subscribed || ble_att_mtu(connection) < CAN_MIN_MTU) {
        return;
    }
    xQueueReset(samples);
    pending_frames = 0;
    portENTER_CRITICAL(&drops_lock);
    drop_baseline = drops;
    portEXIT_CRITICAL(&drops_lock);
    reported_drops = 0;
    subscriber = connection;
    esp_err_t err = twai_node_enable(node);
    subscribed = err == ESP_OK;
    if (!subscribed) {
        ESP_LOGE("BLE_CAN", "Could not enable CAN capture: %s", esp_err_to_name(err));
    }
}

void can_capture_publish(uint16_t value_handle) {
    if (!subscribed) {
        return;
    }
#ifdef CONFIG_MT07_DIAG_CAN_VERBOSE
    static uint32_t last_report_ms;
    const uint32_t now_ms = esp_log_timestamp();
    if (now_ms - last_report_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
        last_report_ms = now_ms;
        ESP_LOGI("BLE_CAN", "CAN buffered: %u frames", (unsigned)uxQueueMessagesWaiting(samples));
    }
#endif
    unsigned mtu = ble_att_mtu(subscriber);
    if (mtu < CAN_MIN_MTU) {
        return;
    }
    unsigned capacity = (mtu - 3 - CAN_BATCH_HEADER) / CAN_RECORD_BYTES;
    if (capacity > CAN_MAX_BATCH) {
        capacity = CAN_MAX_BATCH;
    }
    for (unsigned batch = 0; batch < CAN_BATCHES_PER_TICK; ++batch) {
        can_sample_t sample;
        while (pending_frames < capacity && xQueueReceive(samples, &sample, 0) == pdTRUE) {
            uint8_t *record = pending + CAN_BATCH_HEADER + pending_frames * CAN_RECORD_BYTES;
            put_le32(record, (uint32_t)sample.timestamp_us);
            put_le32(record + 4, (uint32_t)(sample.timestamp_us >> 32));
            put_le32(record + 8, sample.wire_id);
            record[12] = sample.length;
            memcpy(record + 13, sample.data, sizeof(sample.data));
            ++pending_frames;
        }
        portENTER_CRITICAL(&drops_lock);
        uint32_t lost = drops - drop_baseline;
        portEXIT_CRITICAL(&drops_lock);
        if (pending_frames == 0 && lost == reported_drops) {
            return;
        }
        put_le32(pending, lost);
        struct os_mbuf *packet = ble_hs_mbuf_from_flat(
            pending, CAN_BATCH_HEADER + pending_frames * CAN_RECORD_BYTES);
        if (packet == NULL || ble_gatts_notify_custom(subscriber, value_handle, packet) != 0) {
            return;
        }
        pending_frames = 0;
        reported_drops = lost;
    }
}
