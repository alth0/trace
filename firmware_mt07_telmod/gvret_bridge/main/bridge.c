#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "transport.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define GVRET_START 0xF1
#define GVRET_BINARY 0xE7
#define GVRET_EXTENDED_ID (UINT32_C(1) << 31)
#define CAN_PAYLOAD_SIZE 8
#define CAN_BATCH_SIZE 32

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
};

typedef struct {
    uint32_t timestamp_us;
    uint32_t wire_id;
    uint8_t length;
    uint8_t data[CAN_PAYLOAD_SIZE];
} can_sample_t;

typedef struct {
    bool have_prefix;
    bool streaming;
    uint8_t command;
    size_t used;
    size_t expected;
    uint8_t payload[6 + UINT8_MAX];
    int64_t last_byte_us;
} gvret_parser_t;

static twai_node_handle_t can_node;

static void put_le32(uint8_t *bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = (uint8_t)(value >> (8 * i));
    }
}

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

static bool receive_can(twai_node_handle_t node, const twai_rx_done_event_data_t *event,
                        void *context)
{
    (void)event;
    can_sample_t sample = {0};
    twai_frame_t frame = {.buffer = sample.data, .buffer_len = sizeof(sample.data)};
    if (twai_node_receive_from_isr(node, &frame) != ESP_OK) {
        return false;
    }

    sample.timestamp_us = (uint32_t)esp_timer_get_time();
    sample.wire_id = frame.header.id | (frame.header.ide ? GVRET_EXTENDED_ID : 0);
    sample.length = frame.header.dlc > CAN_PAYLOAD_SIZE ? CAN_PAYLOAD_SIZE : frame.header.dlc;
    BaseType_t task_woken = pdFALSE;
    xQueueSendFromISR((QueueHandle_t)context, &sample, &task_woken);
    return task_woken == pdTRUE;
}

#ifdef CONFIG_GVRET_ACTIVE_CAN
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

static void handle_command(const gvret_parser_t *parser)
{
    uint8_t reply[17] = {GVRET_START, parser->command};
    size_t length;

    switch (parser->command) {
    case GVRET_FRAME:
#ifdef CONFIG_GVRET_ACTIVE_CAN
        transmit_can(parser->payload);
#endif
        return;
    case GVRET_TIME_SYNC:
        put_le32(&reply[2], (uint32_t)esp_timer_get_time());
        length = 6;
        break;
    case GVRET_GET_BUS:
#ifdef CONFIG_GVRET_ACTIVE_CAN
        reply[2] = 0x01;
#else
        reply[2] = 0x11;
#endif
        put_le32(&reply[3], CONFIG_GVRET_CAN_BITRATE);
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
    default:
        return;
    }
    gvret_transport_write(reply, length);
}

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

static void parse_byte(gvret_parser_t *parser, uint8_t byte)
{
    const int64_t now = esp_timer_get_time();
    if (now - parser->last_byte_us > 250000) {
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

void app_main(void)
{
    gvret_transport_init();

    QueueHandle_t samples = xQueueCreate(128, sizeof(can_sample_t));
    ESP_ERROR_CHECK(samples ? ESP_OK : ESP_ERR_NO_MEM);

    const twai_onchip_node_config_t can = {
        .io_cfg = {
            .tx = GPIO_NUM_4,
            .rx = GPIO_NUM_5,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .bit_timing = {.bitrate = CONFIG_GVRET_CAN_BITRATE},
        .tx_queue_depth = 1,
        .fail_retry_cnt = 0,
        .flags = {
#ifndef CONFIG_GVRET_ACTIVE_CAN
            .enable_listen_only = true,
#endif
            .no_receive_rtr = true,
        },
    };
    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_can};
    ESP_ERROR_CHECK(twai_new_node_onchip(&can, &can_node));
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(can_node, &callbacks, samples));
    ESP_ERROR_CHECK(twai_node_enable(can_node));

    gvret_parser_t parser = {0};
    uint8_t input[128];
    uint8_t output[CAN_BATCH_SIZE * (12 + CAN_PAYLOAD_SIZE)];
    while (true) {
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
            }
        }
        if (length) {
            gvret_transport_write(output, length);
        } else if (count <= 0) {
            vTaskDelay(1);
        }
    }
}
