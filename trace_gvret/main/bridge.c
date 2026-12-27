/**
 * @file bridge.c
 * @brief Encode and decode GVRET traffic for the board's Classic CAN controller.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>

#include "can_twai.h"
#include "transport.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

/** Prefix for binary commands and replies. */
#define GVRET_START 0xF1
/** Host byte that enables capture streaming. */
#define GVRET_BINARY 0xE7
/** Bit that marks an extended CAN ID on the wire. */
#define GVRET_EXTENDED_ID (UINT32_C(1) << 31)
/** Maximum Classic CAN data length in bytes. */
#define CAN_PAYLOAD_SIZE 8
/** Maximum number of frames processed per bridge loop iteration. */
#define CAN_BATCH_SIZE 32

/**
 * @brief GVRET command bytes recognized by the parser.
 */
enum gvret_command {
    GVRET_FRAME = 0,
    GVRET_TIME_SYNC = 1,
    GVRET_SET_OUTPUTS = 4,
    GVRET_SET_BUS = 5,
    GVRET_GET_BUS = 6,
    GVRET_DEVICE_INFO = 7,
    GVRET_SET_SINGLE_WIRE = 8,
    GVRET_KEEP_ALIVE = 9,
    GVRET_SET_SYSTEM = 10,
    GVRET_ECHO = 11,
    GVRET_BUS_COUNT = 12,
    GVRET_EXTRA_BUSES = 13,
    GVRET_CAN_DIAGNOSTICS = 0x7E, // MT07 diagnostic query, outside the capture packet format.
};

/**
 * @brief CAN data frame copied from the TWAI interrupt to the capture queue.
 */
typedef struct {
    uint32_t timestamp_us;          /**< Low 32 bits of device uptime in microseconds. */
    uint32_t wire_id;               /**< CAN identifier with the GVRET extended-frame flag. */
    uint8_t length;                 /**< Number of payload bytes. */
    uint8_t data[CAN_PAYLOAD_SIZE]; /**< Classic CAN payload. */
} can_sample_t;

/**
 * @brief State for assembling commands from one host byte stream.
 */
typedef struct {
    bool have_prefix;               /**< A binary command prefix has been read. */
    bool streaming;                 /**< The host has enabled captured-frame output. */
    uint8_t command;                /**< Command byte being processed. */
    size_t used;                    /**< Number of command payload bytes received. */
    size_t expected;                /**< Total payload length, or zero when idle. */
    uint8_t payload[6 + UINT8_MAX]; /**< Command header and its declared data bytes. */
    int64_t last_byte_us;           /**< Device uptime when the previous byte arrived. */
} gvret_parser_t;

/** TWAI controller for GVRET bus 0. */
static twai_node_handle_t can_node;
static _Atomic uint32_t can_received;
static _Atomic uint32_t can_dropped;
static _Atomic uint32_t can_last_error;
static uint32_t can_encoded;

enum {
    CAN_MODE_LISTEN_ONLY = 0,
    CAN_MODE_NORMAL = 1,
    CAN_MODE_ACK_RECEIVE = 2,
};

#if defined(CONFIG_MT07_CAN_MODE_NORMAL)
static const uint8_t can_mode = CAN_MODE_NORMAL;
#elif defined(CONFIG_MT07_CAN_MODE_ACK_RECEIVE)
static const uint8_t can_mode = CAN_MODE_ACK_RECEIVE;
#else
static const uint8_t can_mode = CAN_MODE_LISTEN_ONLY;
#endif

/**
 * @brief Write a little-endian 32-bit wire value.
 * @param[out] bytes Destination with space for four bytes.
 * @param[in] value Value to encode.
 */
static void put_le32(uint8_t *bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = (uint8_t)(value >> (8 * i));
    }
}

/**
 * @brief Encode one captured CAN frame as a GVRET bus 0 packet.
 * @param[out] packet Destination with room for 12 bytes plus the payload.
 * @param[in] sample Captured frame to encode.
 * @return The number of bytes written, including the terminating zero.
 */
static size_t encode_sample(uint8_t *packet, const can_sample_t *sample)
{
    packet[0] = GVRET_START;
    packet[1] = GVRET_FRAME;
    put_le32(&packet[2], sample->timestamp_us);
    put_le32(&packet[6], sample->wire_id);
    packet[10] = sample->length; // Bus 0 occupies the high nibble.
    memcpy(&packet[11], sample->data, sample->length);
    packet[11 + sample->length] = 0;
    return 12 + sample->length;
}

/**
 * @brief Queue a captured frame from the TWAI receive interrupt.
 *
 * The frame is timestamped in microseconds and dropped if the queue is full.
 *
 * @param[in] node TWAI controller that received the frame.
 * @param[in] event Receive event supplied by the driver.
 * @param[in] context Capture queue handle supplied during registration.
 * @return True if the queue send woke a higher-priority task.
 */
static bool receive_can(twai_node_handle_t node, const twai_rx_done_event_data_t *event,
                        void *context)
{
    (void)event;
    can_sample_t sample = {0};
    twai_frame_t frame = {.buffer = sample.data, .buffer_len = sizeof(sample.data)};
    if (twai_node_receive_from_isr(node, &frame) != ESP_OK) {
        return false;
    }
    if (frame.header.rtr || frame.header.fdf) {
        return false;
    }

    sample.timestamp_us = (uint32_t)esp_timer_get_time();
    sample.wire_id = frame.header.id | (frame.header.ide ? GVRET_EXTENDED_ID : 0);
    sample.length = frame.header.dlc > CAN_PAYLOAD_SIZE ? CAN_PAYLOAD_SIZE : frame.header.dlc;
    BaseType_t task_woken = pdFALSE;
    atomic_fetch_add_explicit(&can_received, 1, memory_order_relaxed);
    if (xQueueSendFromISR((QueueHandle_t)context, &sample, &task_woken) != pdTRUE) {
        atomic_fetch_add_explicit(&can_dropped, 1, memory_order_relaxed);
    }
    return task_woken == pdTRUE;
}

static bool receive_error(twai_node_handle_t node, const twai_error_event_data_t *event,
                          void *context)
{
    (void)node;
    (void)context;
    atomic_store_explicit(&can_last_error, event->err_flags.val, memory_order_relaxed);
    return false;
}

/** Separate controller-level reception from packet delivery. No bus transmission. */
static void send_can_diagnostics(void)
{
    twai_node_status_t status = {0};
    twai_node_record_t record = {0};
    if (twai_node_get_info(can_node, &status, &record) != ESP_OK) {
        return;
    }
    uint8_t reply[38] = {GVRET_START, GVRET_CAN_DIAGNOSTICS, 1, can_mode, status.state, 0};
    put_le32(&reply[6], CONFIG_MT07_CAN_BITRATE_KBPS * 1000u);
    put_le32(&reply[10], atomic_load_explicit(&can_received, memory_order_relaxed));
    put_le32(&reply[14], atomic_load_explicit(&can_dropped, memory_order_relaxed));
    put_le32(&reply[18], can_encoded);
    put_le32(&reply[22], record.bus_err_num);
    put_le32(&reply[26], atomic_load_explicit(&can_last_error, memory_order_relaxed));
    put_le32(&reply[30], status.rx_error_count);
    put_le32(&reply[34], status.tx_error_count);
    gvret_transport_write(reply, sizeof(reply));
}

#ifdef CONFIG_MT07_CAN_MODE_NORMAL
/**
 * @brief Submit one host frame to TWAI in active CAN mode.
 *
 * Only valid Classic CAN data frames for bus 0 are accepted. The driver owns
 * the transmit buffer until completion. Requests that arrive while a frame
 * is pending are dropped.
 *
 * @param[in] payload Parsed GVRET request with its six-byte transmit header.
 */
static void transmit_can(const uint8_t *payload)
{
    static uint8_t tx_data[CAN_PAYLOAD_SIZE];
    static twai_frame_t frame = {.buffer = tx_data};
    static bool pending;
    const uint32_t wire_id = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                             ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
    const bool extended = (wire_id & GVRET_EXTENDED_ID) != 0;
    const uint32_t id = wire_id & ~GVRET_EXTENDED_ID;
    const uint8_t length = payload[5];

    if (payload[4] != 0 || length > CAN_PAYLOAD_SIZE ||
        id > (extended ? 0x1FFFFFFFu : 0x7FFu)) {
        return;
    }
    // The driver retains the frame and buffer until completion.
    if (pending && twai_node_transmit_wait_all_done(can_node, 0) != ESP_OK) {
        return;
    }

    frame.header = (twai_frame_header_t){.id = id, .ide = extended, .dlc = length};
    frame.buffer_len = length;
    memcpy(tx_data, &payload[6], length);
    pending = twai_node_transmit(can_node, &frame, 0) == ESP_OK;
}
#endif

/**
 * @brief Handle a complete host request and send a reply when applicable.
 * @param[in] parser Parser containing the command and its payload.
 */
static void handle_command(const gvret_parser_t *parser)
{
    uint8_t reply[17] = {GVRET_START, parser->command};
    size_t length;

    switch (parser->command) {
    case GVRET_FRAME:
#ifdef CONFIG_MT07_CAN_MODE_NORMAL
        transmit_can(parser->payload);
#endif
        return;
    case GVRET_TIME_SYNC:
        put_le32(&reply[2], (uint32_t)esp_timer_get_time());
        length = 6;
        break;
    case GVRET_GET_BUS:
        reply[2] = can_mode == CAN_MODE_LISTEN_ONLY ? 0x11 : 0x01;
        put_le32(&reply[3], (CONFIG_MT07_CAN_BITRATE_KBPS * 1000));
        length = 12;
        break;
    case GVRET_DEVICE_INFO:
        reply[2] = 1; // Bridge firmware build number.
        length = 8;
        break;
    case GVRET_KEEP_ALIVE:
        reply[2] = 0xDE;
        reply[3] = 0xAD;
        length = 4;
        break;
    case GVRET_BUS_COUNT:
        reply[2] = 1;
        length = 3;
        break;
    case GVRET_EXTRA_BUSES:
        length = sizeof(reply);
        break;
    case GVRET_CAN_DIAGNOSTICS:
        send_can_diagnostics();
        return;
    default:
        return;
    }
    gvret_transport_write(reply, length);
}

/**
 * @brief Determine how many bytes to read before processing the command or its variable data.
 * @param[in] command GVRET command byte.
 * @return The fixed number of payload bytes.
 */
static size_t command_payload_size(uint8_t command)
{
    switch (command) {
    case GVRET_FRAME:
    case GVRET_ECHO:
        return 6; // CAN ID, bus and payload length.
    case GVRET_SET_BUS:
        return 8;
    case GVRET_SET_OUTPUTS:
    case GVRET_SET_SINGLE_WIRE:
    case GVRET_SET_SYSTEM:
        return 1;
    default:
        return 0;
    }
}

/**
 * @brief Advance the parser by one byte from USB or TCP.
 *
 * A gap longer than the configured frame timeout clears an incomplete command. Capture streaming
 * remains enabled until the transport requests a session reset.
 *
 * @param[in,out] parser State for the current host connection.
 * @param[in] byte Next byte from the transport.
 */
static void parse_byte(gvret_parser_t *parser, uint8_t byte)
{
    const int64_t now = esp_timer_get_time();
    if (now - parser->last_byte_us > CONFIG_MT07_CAN_FRAME_TIMEOUT_MS * INT64_C(1000)) {
        parser->have_prefix = false;
        parser->expected = 0;
    }
    parser->last_byte_us = now;

    if (parser->expected) {
        parser->payload[parser->used++] = byte;
        if ((parser->command == GVRET_FRAME || parser->command == GVRET_ECHO) &&
            parser->used == 6) {
            parser->expected += byte;
        }
        if (parser->used == parser->expected) {
            parser->expected = 0;
            handle_command(parser);
        }
        return;
    }

    if (parser->have_prefix) {
        parser->have_prefix = byte == GVRET_START;
        if (parser->have_prefix) {
            return;
        }
        parser->command = byte;
        parser->used = 0;
        parser->expected = command_payload_size(byte);
        if (!parser->expected) {
            handle_command(parser);
        }
    } else if (byte == GVRET_START) {
        parser->have_prefix = true;
    } else if (byte == GVRET_BINARY) {
        parser->streaming = true;
    }
}

/**
 * @brief Initialize the selected transport and service CAN and GVRET traffic.
 *
 * The main loop processes host commands and batches captured frames.
 * A transport reset clears the parser and capture queue before the next session.
 */
void app_main(void)
{
    if (CONFIG_MT07_PIN_CAN_TX < 0 || CONFIG_MT07_PIN_CAN_RX < 0) {
        ESP_LOGI("GVRET", "CAN disabled by board pin configuration");
        return;
    }
    gvret_transport_init();

    QueueHandle_t samples = xQueueCreate(CONFIG_MT07_CAN_RX_QUEUE_DEPTH, sizeof(can_sample_t));
    ESP_ERROR_CHECK(samples ? ESP_OK : ESP_ERR_NO_MEM);

    const twai_onchip_node_config_t can = {
        .bit_timing = {.bitrate = (CONFIG_MT07_CAN_BITRATE_KBPS * 1000)},
        .tx_queue_depth = 1,
        .fail_retry_cnt = 0,
        .flags = {
#ifdef CONFIG_MT07_CAN_MODE_LISTEN_ONLY
            .enable_listen_only = true,
#endif
            .no_receive_rtr = true,
        },
    };
    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_can, .on_error = receive_error};
    ESP_ERROR_CHECK(can_twai_new_node(can, &can_node));
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(can_node, &callbacks, samples));
    ESP_ERROR_CHECK(twai_node_enable(can_node));

    gvret_parser_t parser = {0};
    uint8_t input[128];
    uint8_t output[CAN_BATCH_SIZE * (12 + CAN_PAYLOAD_SIZE)];
#ifdef CONFIG_MT07_DIAG_CAN_VERBOSE
    uint32_t last_report_ms = 0;
#endif
    while (true) {
#ifdef CONFIG_MT07_DIAG_CAN_VERBOSE
        const uint32_t now_ms = esp_log_timestamp();
        if (now_ms - last_report_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
            last_report_ms = now_ms;
            ESP_LOGI("GVRET", "CAN buffered: %u frames", (unsigned)uxQueueMessagesWaiting(samples));
        }
#endif
        int count = gvret_transport_read(input, sizeof(input));
        if (count < 0) {
            if (parser.have_prefix || parser.expected || parser.streaming) {
                parser = (gvret_parser_t){0};
            }
            xQueueReset(samples);
        }
        for (int i = 0; i < count; ++i) {
            parse_byte(&parser, input[i]);
        }

        can_sample_t sample;
        size_t length = 0;
        for (unsigned i = 0; i < CAN_BATCH_SIZE && xQueueReceive(samples, &sample, 0); ++i) {
            if (parser.streaming) {
                length += encode_sample(&output[length], &sample);
                ++can_encoded;
            }
        }
        if (length) {
            gvret_transport_write(output, length);
        } else if (count <= 0) {
            vTaskDelay(1);
        }
    }
}
