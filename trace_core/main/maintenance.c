// TRACE Core OTA v1 and v2. The main task owns flash. NimBLE only queues bounded writes.
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "trace_board_io.h"

#if !CONFIG_SECURE_SIGNED_ON_UPDATE || !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE || !CONFIG_PARTITION_TABLE_CUSTOM
#error "Use the signed OTA build profile"
#endif

enum { NORMAL, ARMED, RECEIVING, CHECKING, REBOOTING, FAILED, TRIAL };
typedef struct { uint16_t len; uint8_t bytes[244]; } packet_t;
static QueueHandle_t packets;
static uint16_t fast_handle;
static atomic_uint peer;
static uint8_t *block;

static void acknowledge(uint32_t base, uint32_t next) {
    uint32_t ack[] = {base, next};
    struct os_mbuf *om = ble_hs_mbuf_from_flat(ack, sizeof ack);
    if (om) ble_gatts_notify_custom(atomic_load(&peer), fast_handle, om);
}

static atomic_bool disconnected, sampled;
static atomic_uint phase, written;
static uint32_t version;

static uint32_t build_number(const char *s) {
    char *end;
    unsigned long n = strtoul(s, &end, 10);
    return *end || n > INT32_MAX ? 0 : n;
}

void maintenance_sample(void) {
    if (phase == TRIAL) atomic_store(&sampled, true);
}

void maintenance_task_failed(void) {
    if (phase == TRIAL) esp_restart(); // Pending verification will roll back.
}
bool maintenance_active(void) { return packets != NULL; }
void maintenance_disconnect(void) {
    if (packets) atomic_store(&disconnected, true);
}

static int access_update(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (ctx->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint32_t reply[] = {1, version, atomic_load(&phase), atomic_load(&written)};
        return os_mbuf_append(ctx->om, reply, sizeof reply) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    unsigned state = atomic_load(&phase);
    if (!packets || (state != ARMED && state != RECEIVING) || atomic_load(&disconnected))
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    packet_t p = {.len = OS_MBUF_PKTLEN(ctx->om)};
    if (!p.len || p.len > sizeof p.bytes || os_mbuf_copydata(ctx->om, 0, p.len, p.bytes))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if ((attr == fast_handle) != (p.bytes[0] == 6 || p.bytes[0] == 7))
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    atomic_store(&peer, conn);
    return xQueueSend(packets, &p, 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

#define UPDATE_UUID(id) BLE_UUID128_DECLARE(id,0,0,0,0xad,0xde,0x42,0x81,0xa3,0x49,0x12,0x41,0x45,0x43,0x52,0x54)
static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = UPDATE_UUID(1),
     .characteristics = (struct ble_gatt_chr_def[]) {
        {.uuid = UPDATE_UUID(2), .access_cb = access_update,
         .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE},
        {.uuid = UPDATE_UUID(3), .access_cb = access_update, .val_handle = &fast_handle,
         .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY}, {0}}},
    {0}
};

int maintenance_register(void) {
    return ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services);
}

void maintenance_init(void) {
    version = build_number(esp_app_get_description()->version);
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        phase = TRIAL;
        return;
    }
    if (!version || !mt07_func_active()) return;
    for (int i = 0; i < 40; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!mt07_func_active()) return;
    }
    mt07_stat_set(true);
    for (int i = 0; i < 200 && mt07_func_active(); ++i) vTaskDelay(pdMS_TO_TICKS(50));
    mt07_stat_set(false);
    if (mt07_func_active()) esp_restart();
    block = malloc(4096);
    if (!block) esp_restart();
    packets = xQueueCreate(32, sizeof(packet_t));
    if (!packets) esp_restart();
    phase = ARMED;
}

void maintenance_health(void) {
    if (phase != TRIAL) return;
    for (int i = 0; i < 150; ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (i >= 29 && ble_hs_synced() && atomic_exchange(&sampled, false)) {
            vTaskDelay(pdMS_TO_TICKS(500));
            if (sampled && ble_hs_synced() && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
                phase = NORMAL;
                return;
            }
        }
    }
    esp_ota_mark_app_invalid_rollback_and_reboot();
    esp_restart();
}

// CRC-32/ISO-HDLC, matching java.util.zip.CRC32 and zlib.
static uint32_t block_crc(const uint8_t *data, size_t length) {
    uint32_t crc = UINT32_MAX;
    while (length--) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool receive_image(void) {
    bool fast = false;
    uint32_t buffered = 0;
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot || slot->size != 0x400000) return false;
    esp_ota_handle_t handle = 0;
    uint32_t size = 0, target = 0, offset = 0;
    int64_t deadline = esp_timer_get_time() + 180000000;
    while (!disconnected && esp_timer_get_time() < deadline) {
        packet_t p;
        mt07_stat_set((esp_timer_get_time() / (size ? 100000 : 500000)) & 1);
        if (!xQueueReceive(packets, &p, pdMS_TO_TICKS(100))) continue;
        // Reinstall is a distinct, explicitly confirmed request on either transport.
        const uint8_t op = p.bytes[0];
        if (!size && p.len == 9 && (op == 1 || op == 5 || op == 8 || op == 9)) {
            const bool reinstall = op == 8 || op == 9;
            fast = op == 5 || op == 9;
            memcpy(&size, p.bytes + 1, 4);
            memcpy(&target, p.bytes + 5, 4);
            if (size < 8192 || size > slot->size || size % 4096 ||
                (reinstall ? target != version : target <= version) ||
                esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) return false;
            phase = RECEIVING;
        } else if (fast && p.len > 5 && p.bytes[0] == 6) {
            uint32_t pos, count = p.len - 5;
            memcpy(&pos, p.bytes + 1, 4);
            // A retry starts at the last durable offset. Ignore gaps and stale packets.
            if (pos == offset) buffered = 0;
            if (pos != offset + buffered || count > 4096 - buffered || offset >= size) continue;
            memcpy(block + buffered, p.bytes + 5, count);
            buffered += count;
        } else if (fast && p.len == 9 && p.bytes[0] == 7) {
            uint32_t base, crc;
            memcpy(&base, p.bytes + 1, 4);
            memcpy(&crc, p.bytes + 5, 4);
            if (base == offset) {
                if (offset < size && buffered == 4096 && block_crc(block, buffered) == crc) {
                    if (esp_ota_write(handle, block, buffered) != ESP_OK) break;
                    offset += buffered;
                    written = offset;
                }
                buffered = 0;
            }
            acknowledge(base, offset);
        } else if (!fast && size && p.len > 5 && p.bytes[0] == 2) {
            uint32_t pos, count = p.len - 5;
            memcpy(&pos, p.bytes + 1, 4);
            if (pos != offset || count > size - offset ||
                esp_ota_write(handle, p.bytes + 5, count) != ESP_OK) break;
            offset += count;
            written = offset;
        } else if (size && offset == size && p.len == 1 && p.bytes[0] == 3) {
            phase = CHECKING;
            esp_app_desc_t desc;
            // IDF checks the RSA signature against the running image's trusted signer.
            if (esp_ota_end(handle) != ESP_OK ||
                esp_ota_get_partition_description(slot, &desc) != ESP_OK ||
                strncmp(desc.project_name, "trace_core", sizeof desc.project_name) ||
                desc.version[sizeof desc.version - 1] || build_number(desc.version) != target ||
                disconnected || esp_ota_set_boot_partition(slot) != ESP_OK) return false;
            return true;
        } else break; // Includes explicit cancel.
        deadline = esp_timer_get_time() + 15000000;
    }
    if (handle) esp_ota_abort(handle);
    return false;
}

void maintenance_run(void) {
    phase = receive_image() ? REBOOTING : FAILED;
    vTaskDelay(pdMS_TO_TICKS(2500));
    esp_restart();
}
