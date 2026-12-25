#include "hil_model.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "can_twai.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define SCHEDULER_PERIOD_US 10000u
#define STATUS_INTERVAL_MS 500u

typedef struct {
    hil_config_t config;
    uint64_t received_us;
} hil_update_t;

typedef struct {
    twai_frame_t frame;
    uint8_t bytes[8];
    bool busy;
    uint32_t sent;
    uint32_t failed;
    uint32_t skipped;
} hil_slot_t;

typedef enum {
    HIL_IDLE,
    HIL_RUNNING,
    HIL_EXPIRED,
    HIL_BUS_OFF,
} hil_run_state_t;

static const char *TAG = "MT07_HIL";
static twai_node_handle_t can_node;
static QueueHandle_t updates;
static TaskHandle_t tx_task;
static esp_timer_handle_t scheduler;
static hil_slot_t slots[HIL_FRAME_COUNT];
/* The transmitter task and TX-completion ISR share slot ownership and counters. */
static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t applied_sequence;
static uint16_t applied_mask;
static hil_run_state_t run_state;

static bool on_tx_done(twai_node_handle_t node, const twai_tx_done_event_data_t *event, void *arg) {
    (void)node;
    (void)arg;
    portENTER_CRITICAL_ISR(&stats_lock);
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        if (event->done_tx_frame == &slots[i].frame) {
            if (event->is_tx_success) ++slots[i].sent;
            else ++slots[i].failed;
            slots[i].busy = false;
            break;
        }
    }
    portEXIT_CRITICAL_ISR(&stats_lock);
    return false;
}

static bool on_rx_done(twai_node_handle_t node, const twai_rx_done_event_data_t *event, void *arg) {
    (void)event;
    (void)arg;
    uint8_t data[8];
    twai_frame_t frame = {.buffer = data, .buffer_len = sizeof(data)};
    // Drain any received traffic. The HiL generator responds only to serial.
    twai_node_receive_from_isr(node, &frame);
    return false;
}

static void transmit(const hil_config_t *config, unsigned index, uint32_t due) {
    hil_slot_t *slot = &slots[index];
    portENTER_CRITICAL(&stats_lock);
    // Never queue a backlog of obsolete values for an ID.
    slot->skipped += due - 1;
    if (slot->busy) {
        ++slot->skipped;
        portEXIT_CRITICAL(&stats_lock);
        return;
    }
    slot->busy = true;
    portEXIT_CRITICAL(&stats_lock);

    hil_encode_frame(config, (hil_frame_index_t)index, slot->bytes);
    slot->frame = (twai_frame_t){
        .header = {.id = hil_frames[index].id, .dlc = config->frames[index].dlc},
        .buffer = slot->bytes,
        .buffer_len = config->frames[index].dlc,
    };
    if (twai_node_transmit(can_node, &slot->frame, 0) != ESP_OK) {
        portENTER_CRITICAL(&stats_lock);
        slot->busy = false;
        ++slot->skipped;
        portEXIT_CRITICAL(&stats_lock);
    }
}

static void scheduler_tick(void *arg) {
    (void)arg;
    xTaskNotifyGive(tx_task);
}

static void run_transmitter(void *arg) {
    (void)arg;
    hil_update_t current = {0};
    hil_default_config(&current.config);
    uint64_t deadlines[HIL_FRAME_COUNT] = {0};
    bool was_running = false;
    uint16_t previous_mask = 0;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        hil_update_t update;
        if (xQueueReceive(updates, &update, 0) == pdTRUE) current = update;
        uint64_t now = (uint64_t)esp_timer_get_time();
        twai_node_status_t can_status = {0};
        const bool bus_off = twai_node_get_info(can_node, &can_status, NULL) != ESP_OK ||
                             can_status.state == TWAI_ERROR_BUS_OFF;
        hil_run_state_t state = HIL_IDLE;
        if (current.config.run && current.config.enabled_mask) {
            if (bus_off) state = HIL_BUS_OFF;
            else if (now - current.received_us >= (uint64_t)CONFIG_MT07_HIL_HEARTBEAT_MS * 1000)
                state = HIL_EXPIRED;
            else state = HIL_RUNNING;
        }
        bool running = state == HIL_RUNNING;
        portENTER_CRITICAL(&stats_lock);
        applied_sequence = current.config.sequence;
        applied_mask = current.config.enabled_mask;
        run_state = state;
        portEXIT_CRITICAL(&stats_lock);
        if (running) {
            for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
                uint16_t bit = UINT16_C(1) << i;
                if (!(current.config.enabled_mask & bit)) continue;
                if (!was_running || !(previous_mask & bit)) deadlines[i] = now;
                uint32_t due = hil_due(now, &deadlines[i], (uint32_t)hil_frames[i].period_ms * 1000);
                if (due) transmit(&current.config, i, due);
            }
        }
        was_running = running;
        previous_mask = current.config.enabled_mask;
    }
}

static void usb_write(const char *text) {
    if (usb_serial_jtag_is_connected()) {
        usb_serial_jtag_write_bytes(text, strlen(text), pdMS_TO_TICKS(20));
    }
}

static void queue_config(const hil_config_t *config) {
    hil_update_t update = {.config = *config, .received_us = (uint64_t)esp_timer_get_time()};
    xQueueOverwrite(updates, &update);
}

static void send_hello(void) {
    char reply[100];
    snprintf(reply, sizeof(reply), "HELLO MT07-HIL 1 %d %d %d\n",
             CONFIG_MT07_CAN_BITRATE_KBPS,
#ifdef CONFIG_MT07_HIL_NO_ACK
             1,
#else
             0,
#endif
             CONFIG_MT07_HIL_HEARTBEAT_MS);
    usb_write(reply);
}

static void process_line(char *line, hil_config_t *config) {
    if (strcmp(line, "HELLO") == 0) {
        send_hello();
    } else if (strcmp(line, "STOP") == 0) {
        config->run = false;
        queue_config(config);
        usb_write("STOPPED\n");
    } else {
        hil_config_t next;
        if (!hil_parse_set(line, &next)) {
            usb_write("ERR invalid SET\n");
            return;
        }
        *config = next;
        queue_config(config);
        char reply[40];
        snprintf(reply, sizeof(reply), "ACK %" PRIu32 "\n", config->sequence);
        usb_write(reply);
    }
}

static void send_status(void) {
    twai_node_status_t can_status = {0};
    twai_node_record_t can_record = {0};
    twai_node_get_info(can_node, &can_status, &can_record);
    uint32_t seq, counts[HIL_FRAME_COUNT][3];
    uint16_t mask;
    hil_run_state_t state;
    portENTER_CRITICAL(&stats_lock);
    seq = applied_sequence;
    mask = applied_mask;
    state = run_state;
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        counts[i][0] = slots[i].sent;
        counts[i][1] = slots[i].failed;
        counts[i][2] = slots[i].skipped;
    }
    portEXIT_CRITICAL(&stats_lock);
    char reply[HIL_MAX_LINE];
    int used = snprintf(reply, sizeof(reply),
                        "STAT %" PRIu32 " %" PRIu32 " %u %u %u %" PRIu32 " %u %u",
                        (uint32_t)(esp_timer_get_time() / 1000), seq, (unsigned)state, (unsigned)mask,
                        (unsigned)can_status.state, can_record.bus_err_num,
                        (unsigned)can_status.tx_error_count, (unsigned)can_status.rx_error_count);
    if (used < 0 || (size_t)used >= sizeof(reply)) return;
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        int n = snprintf(reply + used, sizeof(reply) - used, " %" PRIu32 " %" PRIu32 " %" PRIu32,
                         counts[i][0], counts[i][1], counts[i][2]);
        if (n < 0 || (size_t)n >= sizeof(reply) - (size_t)used) return;
        used += n;
    }
    if ((size_t)used + 2 > sizeof(reply)) return;
    reply[used++] = '\n';
    reply[used] = '\0';
    usb_write(reply);
}

static void run_serial(void *arg) {
    (void)arg;
    hil_config_t config;
    hil_default_config(&config);
    char line[HIL_MAX_LINE];
    size_t used = 0;
    bool discard = false;
    bool connected = false;
    uint32_t last_status = 0;
    uint8_t input[128];
    while (true) {
        if (!usb_serial_jtag_is_connected()) {
            if (connected) {
                config.run = false;
                queue_config(&config);
            }
            connected = false;
            used = 0;
            discard = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        connected = true;
        int length = usb_serial_jtag_read_bytes(input, sizeof(input), pdMS_TO_TICKS(20));
        for (int i = 0; i < length; ++i) {
            char c = (char)input[i];
            if (c == '\r') continue;
            if (c == '\n') {
                if (discard) usb_write("ERR line too long or invalid\n");
                else if (used) {
                    line[used] = '\0';
                    process_line(line, &config);
                }
                used = 0;
                discard = false;
            } else if (!discard) {
                if (used == sizeof(line) - 1 || (c != '\t' && (c < 32 || c > 126))) discard = true;
                else line[used++] = c;
            }
        }
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
        if (now - last_status >= STATUS_INTERVAL_MS) {
            last_status = now;
            send_status();
        }
    }
}

void app_main(void) {
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 4096, .rx_buffer_size = 2048};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    updates = xQueueCreate(1, sizeof(hil_update_t));
    ESP_ERROR_CHECK(updates ? ESP_OK : ESP_ERR_NO_MEM);

    twai_onchip_node_config_t can = {
        .bit_timing = {.bitrate = CONFIG_MT07_CAN_BITRATE_KBPS * 1000},
        .tx_queue_depth = HIL_FRAME_COUNT,
        .fail_retry_cnt = 0,
        .flags = {
#ifdef CONFIG_MT07_HIL_NO_ACK
            .enable_self_test = true,
#endif
            .no_receive_rtr = true,
        },
    };
    const twai_event_callbacks_t callbacks = {.on_tx_done = on_tx_done, .on_rx_done = on_rx_done};
    ESP_ERROR_CHECK(can_twai_new_node(can, &can_node));
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(can_node, &callbacks, NULL));
    ESP_ERROR_CHECK(twai_node_enable(can_node));

    ESP_ERROR_CHECK(xTaskCreate(run_transmitter, "hil_can", 4096, NULL, 5, &tx_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(run_serial, "hil_serial", 4096, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    esp_timer_create_args_t timer = {
        .callback = scheduler_tick,
        .name = "hil_10ms",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer, &scheduler));
    ESP_ERROR_CHECK(esp_timer_start_periodic(scheduler, SCHEDULER_PERIOD_US));
    ESP_LOGI(TAG, "Waiting for serial start at %d kbit/s", CONFIG_MT07_CAN_BITRATE_KBPS);
}
