/**
 * @file ble_telemetry.c
 * @brief NimBLE advertising, GATT service, and sensor notification scheduling.
 */

#include "ble_telemetry.h"
#include <stdatomic.h>
#include "telemetry_payload.h"
#include "virtual_brake.h"

#include "esp_log.h"
#include "esp_bt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/endian.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static atomic_bool connected;

bool ble_telemetry_connected(void) {
    return atomic_load(&connected);
}

#ifdef CONFIG_MT07_PROJECT_ATTITUDE
#define LEAN_PACKET_SIZE 9
#define ENGINE_PACKET_SIZE 8
#define ENGINE_PUBLISH_HZ 60u
#define ENGINE_PUBLISH_INTERVAL_US ((1000000u + ENGINE_PUBLISH_HZ - 1u) / ENGINE_PUBLISH_HZ)
#define VEHICLE_PUBLISH_DIVIDER 3u
#define CALIBRATION_PACKET_SIZE 11
#define GYRO_CALIBRATION_PACKET_SIZE 9
#define FOC_PACKET_SIZE 15
#define BATTERY_PACKET_SIZE 7
#define CALIBRATION_START 1
#endif
#define PUBLISH_INTERVAL_US ((1000000u + CONFIG_MT07_BLE_NOTIFY_HZ / 2) / CONFIG_MT07_BLE_NOTIFY_HZ)

/** Logging tag for the BLE service. */
static const char *TAG = "BLE_TEST";

/** Construct a telemetry UUID in NimBLE byte order.
 * Service ends in 0001,
 * IMU ends in 0002, GPS in 0003, lean in 0004 and GPS replay in 0005.
 * @param suffix Least significant UUID byte.
 */
#define TELEMETRY_UUID(suffix) BLE_UUID128_INIT(suffix, 0x00, 0x3B, 0x78, \
    0x14, 0x92, 0xE2, 0x91, 0xEB, 0x4C, 0xB6, 0x92, 0x00, 0x07, 0x74, 0x4D)

/** UUID of the telemetry service. */
static const ble_uuid128_t service_uuid = TELEMETRY_UUID(0x01);
#ifdef CONFIG_MT07_BLE_RAW_IMU
static const ble_uuid128_t imu_uuid = TELEMETRY_UUID(0x02);
#endif
/** UUID of the GPS characteristic. */
static const ble_uuid128_t gps_uuid = TELEMETRY_UUID(0x03);
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
static const ble_uuid128_t lean_uuid = TELEMETRY_UUID(0x04);
static const ble_uuid128_t engine_uuid = TELEMETRY_UUID(0x08);
static const ble_uuid128_t calibration_uuid = TELEMETRY_UUID(0x06);
static const ble_uuid128_t gyro_calibration_uuid = TELEMETRY_UUID(0x09);
static const ble_uuid128_t battery_uuid = TELEMETRY_UUID(0x0A);
static const ble_uuid128_t foc_uuid = TELEMETRY_UUID(0x0B);
static const ble_uuid128_t vehicle_uuid = TELEMETRY_UUID(0x0C);
static QueueHandle_t lean_queue;
/** ISR writes replace the pending engine reading. The BLE host consumes the newest one. */
static QueueHandle_t vehicle_queue;
typedef struct {
    uint32_t timestamp_ms;
    float forward_m_s2;
    bool valid;
} brake_input_t;
static QueueHandle_t brake_input_queue;
static esp_timer_handle_t engine_publish_timer;
static struct ble_npl_event engine_publish_event;
static QueueHandle_t calibration_status_queue;
static QueueHandle_t calibration_requests;
static QueueHandle_t gyro_calibration_status_queue;
static QueueHandle_t gyro_calibration_requests;
static QueueHandle_t foc_status_queue;
static QueueHandle_t foc_requests;
static QueueHandle_t battery_queue;
#endif
/** UUID of the GPS input for offline EKF replay. */
static const ble_uuid128_t gps_replay_uuid = TELEMETRY_UUID(0x05);
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
/** Notification-only CAN batches for the bletest recorder. */
static const ble_uuid128_t can_uuid = TELEMETRY_UUID(0x07);
/** GATT value handle for CAN batches. */
static uint16_t can_value_handle;
/** Queue CAN publishing behind the pending sensor notifications. */
static struct ble_npl_event can_publish_event;
/** Capture operations supplied by the application at startup. */
static ble_telemetry_can_hooks_t can_capture;
#endif

#ifdef CONFIG_MT07_BLE_RAW_IMU
/** Single-item queue for the newest IMU sample. */
static QueueHandle_t imu_queue;
#endif
/** Single-item queue for the newest GPS sample. */
static QueueHandle_t gps_queue;
/** Timer for publishing the newest samples on the host task. */
static esp_timer_handle_t publish_timer;
/** Event that transfers timer ticks to the NimBLE host task. */
static struct ble_npl_event publish_event;
/** Address type selected by NimBLE during host synchronization. */
static uint8_t address_type;

/** Read and notify value owned by the NimBLE host task. */
typedef struct {
    uint16_t handle;                 /**< GATT value handle. */
    uint8_t bytes[GPS_PACKET_SIZE];   /**< Encoded value. */
    uint8_t length;                  /**< Number of payload bytes. */
    bool available;                  /**< At least one sample has been published. */
} characteristic_value_t;

// These values are only accessed on the NimBLE host's event queue.
#ifdef CONFIG_MT07_BLE_RAW_IMU
/** Most recently published IMU characteristic value. */
static characteristic_value_t imu_value = {.length = IMU_PACKET_SIZE};
#endif
/** Most recently published GPS characteristic value. */
static characteristic_value_t gps_value = {.length = GPS_PACKET_SIZE};
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
static characteristic_value_t lean_value = {.length = LEAN_PACKET_SIZE};
static characteristic_value_t engine_value = {.length = ENGINE_PACKET_SIZE};
static characteristic_value_t vehicle_value = {.length = VEHICLE_PACKET_SIZE};
static characteristic_value_t calibration_value = {.length = CALIBRATION_PACKET_SIZE};
static characteristic_value_t gyro_calibration_value = {.length = GYRO_CALIBRATION_PACKET_SIZE};
static characteristic_value_t foc_value = {.length = FOC_PACKET_SIZE};
static characteristic_value_t battery_value = {.length = BATTERY_PACKET_SIZE};
#endif
/** Most recently published GPS input for replay. */
static characteristic_value_t gps_replay_value = {.length = GPS_REPLAY_PACKET_SIZE};

/**
 * @brief Copy the most recent characteristic value into a GATT response.
 * @param connection Connection handle supplied by NimBLE.
 * @param attribute Value handle supplied by NimBLE.
 * @param context GATT access operation and response buffer.
 * @param arg Characteristic value associated with this callback.
 * @return Zero on success, or a BLE ATT error.
 */
static int read_telemetry(uint16_t connection, uint16_t attribute,
                          struct ble_gatt_access_ctxt *context, void *arg) {
    (void)connection;
    (void)attribute;
    characteristic_value_t *value = arg;
    if (context->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    if (!value->available) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return os_mbuf_append(context->om, value->bytes, value->length) == 0 ?
           0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

#ifdef CONFIG_MT07_PROJECT_ATTITUDE
/** Accept a one-byte start request and hand it off to the IMU task. */
#ifdef CONFIG_MT07_OTA
extern int maintenance_register(void);
extern void maintenance_disconnect(void);
extern bool maintenance_active(void);
#endif

static int access_calibration(uint16_t connection, uint16_t attribute,
                              struct ble_gatt_access_ctxt *context, void *arg) {
#ifdef CONFIG_MT07_OTA
    if (maintenance_active() && context->op == BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
#endif
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return read_telemetry(connection, attribute, context, arg);
    }

    uint8_t command;
    if (OS_MBUF_PKTLEN(context->om) != sizeof(command)) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (os_mbuf_copydata(context->om, 0, sizeof(command), &command) != 0 ||
        command != CALIBRATION_START) {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
    if (calibration_value.available &&
        (calibration_value.bytes[10] == BLE_CALIBRATION_COLLECTING ||
         calibration_value.bytes[10] == BLE_CALIBRATION_INITIALIZING)) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (gyro_calibration_value.available &&
        (gyro_calibration_value.bytes[7] == BLE_GYRO_CHECKING ||
         gyro_calibration_value.bytes[7] == BLE_GYRO_RETRIMMING)) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (foc_value.available &&
        (foc_value.bytes[13] == BLE_FOC_CHECKING || foc_value.bytes[13] == BLE_FOC_RUNNING)) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    QueueHandle_t requests = arg == &foc_value ? foc_requests :
        arg == &gyro_calibration_value ? gyro_calibration_requests : calibration_requests;
    return xQueueSend(requests, &command, 0) == pdTRUE ? 0 : BLE_ATT_ERR_UNLIKELY;
}
#endif

#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
/**
 * @brief Reject direct access to the notification-only CAN value.
 * @param connection Connection handle supplied by NimBLE.
 * @param attribute Value handle supplied by NimBLE.
 * @param context Requested access operation.
 * @param arg Unused callback argument.
 * @return ATT permission error.
 */
static int access_can(uint16_t connection, uint16_t attribute,
                      struct ble_gatt_access_ctxt *context, void *arg) {
#ifdef CONFIG_MT07_OTA
    if (maintenance_active()) return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
#endif
    (void)connection;
    (void)attribute;
    (void)arg;
    return context->op == BLE_GATT_ACCESS_OP_READ_CHR ?
           BLE_ATT_ERR_READ_NOT_PERMITTED : BLE_ATT_ERR_WRITE_NOT_PERMITTED;
}
#endif

/** Telemetry service definition with read and notify characteristics. */
static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = (const struct ble_gatt_chr_def[]) {
#ifdef CONFIG_MT07_BLE_RAW_IMU
            {
                .uuid = &imu_uuid.u,
                .access_cb = read_telemetry,
                .arg = &imu_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &imu_value.handle,
            },
#endif
            {
                .uuid = &gps_uuid.u,
                .access_cb = read_telemetry,
                .arg = &gps_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &gps_value.handle,
            },
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
            {
                .uuid = &lean_uuid.u,
                .access_cb = read_telemetry,
                .arg = &lean_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &lean_value.handle,
            },
            {
                .uuid = &calibration_uuid.u,
                .access_cb = access_calibration,
                .arg = &calibration_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_WRITE,
                .val_handle = &calibration_value.handle,
            },
#endif
            {
                .uuid = &gps_replay_uuid.u,
                .access_cb = read_telemetry,
                .arg = &gps_replay_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &gps_replay_value.handle,
            },
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
            {
                .uuid = &can_uuid.u,
                .access_cb = access_can,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &can_value_handle,
            },
#endif
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
            {
                .uuid = &engine_uuid.u,
                .access_cb = read_telemetry,
                .arg = &engine_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &engine_value.handle,
            },
            {
                .uuid = &gyro_calibration_uuid.u,
                .access_cb = access_calibration,
                .arg = &gyro_calibration_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_WRITE,
                .val_handle = &gyro_calibration_value.handle,
            },
            {
                .uuid = &battery_uuid.u,
                .access_cb = read_telemetry,
                .arg = &battery_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &battery_value.handle,
            },
            {
                .uuid = &foc_uuid.u,
                .access_cb = access_calibration,
                .arg = &foc_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_WRITE,
                .val_handle = &foc_value.handle,
            },
            {
                .uuid = &vehicle_uuid.u,
                .access_cb = read_telemetry,
                .arg = &vehicle_value,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &vehicle_value.handle,
            },
#endif
            {0},
        },
    },
    {0},
};

#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
/**
 * @brief Publish CAN frames after the sensor notification event.
 * @param event Unused NimBLE host event.
 */
static void publish_can(struct ble_npl_event *event) {
    (void)event;
    can_capture.publish(can_value_handle);
}
#endif

#ifdef CONFIG_MT07_PROJECT_ATTITUDE
/** Publish engine telemetry on its own fixed cadence, independently of other sensors. */
static void publish_engine(struct ble_npl_event *event) {
    (void)event;
    if (!ble_hs_synced()) {
        return;
    }

    static vehicle_can_sample_t vehicle;
    static uint32_t last_engine_timestamp;
    static uint16_t last_vehicle_mask;
    static bool engine_was_valid;
    static unsigned vehicle_tick;
    xQueueReceive(vehicle_queue, &vehicle, 0);
    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    uint16_t valid = vehicle_fresh_mask(&vehicle, now_ms);
    static brake_input_t brake_input;
    static virtual_brake_t brake;
    xQueueReceive(brake_input_queue, &brake_input, 0);
    const bool brake_valid = brake_input.valid && isfinite(brake_input.forward_m_s2) &&
        now_ms - brake_input.timestamp_ms <= VIRTUAL_BRAKE_INPUT_TIMEOUT_MS &&
        (valid & VEH_VALID(VEH_APS)) != 0;
    const bool brake_active = virtual_brake_update(&brake, now_ms, brake_valid,
        brake_input.forward_m_s2, vehicle.aps * (100.0f / 31672.0f));
    if (brake_valid) valid |= VEH_VIRTUAL_BRAKE_VALID;
    const bool engine_valid = (valid & VEH_VALID(VEH_ENGINE)) != 0;
    const uint32_t engine_timestamp = vehicle.timestamp_ms[VEH_ENGINE];
    if (!engine_value.available || engine_valid != engine_was_valid ||
        (engine_valid && engine_timestamp != last_engine_timestamp)) {
        put_le32(engine_value.bytes, engine_valid ? engine_timestamp : now_ms);
        put_le16(engine_value.bytes + 4, engine_valid ? vehicle.rpm : 0);
        engine_value.bytes[6] = engine_valid ? vehicle.gear : BLE_ENGINE_GEAR_UNKNOWN;
        engine_value.bytes[7] = engine_valid ? 1 : 0;
        engine_value.available = true;
        last_engine_timestamp = engine_timestamp;
        engine_was_valid = engine_valid;
        ble_gatts_chr_updated(engine_value.handle);
    }
    // The additional CAN values use a 20 Hz snapshot, independent of the
    // incoming frame rate. The legacy tachometer remains at up to 60 Hz.
    if (++vehicle_tick < VEHICLE_PUBLISH_DIVIDER) return;
    vehicle_tick = 0;
    if (valid == 0 && last_vehicle_mask == 0 && vehicle_value.available) return;
    last_vehicle_mask = valid;
    uint8_t *bytes = vehicle_value.bytes;
    put_le32(bytes, now_ms);
    put_le16(bytes + 4, valid);
    bytes[6] = vehicle.ecu_gear | (vehicle.tcs << 3);
    bytes[7] = vehicle.pwr | (vehicle.pwr_dash << 2) |
        (vehicle.starter ? 0x10 : 0) | (vehicle.first_start ? 0x20 : 0) |
        (brake_active ? 0x40 : 0) | (vehicle.neutral ? 0x80 : 0);
    bytes[8] = vehicle.rear_pulses;
    bytes[9] = vehicle.water_temp;
    bytes[10] = vehicle.air_temp;
    put_le16(bytes + 11, vehicle.rear_speed);
    put_le16(bytes + 13, vehicle.front_speed);
    put_le16(bytes + 15, vehicle.aps);
    put_le16(bytes + 17, vehicle.tps);
    bytes[19] = vehicle.commanded_tps;
    vehicle_value.available = true;
    ble_gatts_chr_updated(vehicle_value.handle);
}
#endif

/**
 * @brief Publish new queue samples on the NimBLE host task.
 * @param event Publish event from the host queue.
 */
static void publish_samples(struct ble_npl_event *event) {
#ifdef CONFIG_MT07_OTA
    if (maintenance_active()) return;
#endif
    (void)event;
    if (!ble_hs_synced()) {
        return;
    }
#ifdef CONFIG_MT07_BLE_RAW_IMU
    bmi270_sample_t imu;
    if (xQueueReceive(imu_queue, &imu, 0) == pdTRUE) {
        telemetry_encode_imu(imu_value.bytes, &imu);
        imu_value.available = true;
        ble_gatts_chr_updated(imu_value.handle);
    }
#endif

#ifdef CONFIG_MT07_DIAG_BLE_VERBOSE
    static uint32_t last_report_ms;
    const uint32_t now_ms = esp_log_timestamp();
    if (now_ms - last_report_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
        last_report_ms = now_ms;
        ESP_LOGI(TAG, "BLE scheduler %d Hz, GPS published=%d",
                 CONFIG_MT07_BLE_NOTIFY_HZ, gps_value.available);
    }
#endif
    gps_sample_t gps;
    if (xQueueReceive(gps_queue, &gps, 0) == pdTRUE) {
        telemetry_encode_gps(gps_value.bytes, &gps);
        gps_value.available = true;
        ble_gatts_chr_updated(gps_value.handle);
        telemetry_encode_gps_replay(gps_replay_value.bytes, &gps);
        gps_replay_value.available = true;
        ble_gatts_chr_updated(gps_replay_value.handle);
    }
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
    ble_lean_sample_t lean;
    if (xQueueReceive(lean_queue, &lean, 0) == pdTRUE) {
        put_le32(lean_value.bytes, lean.timestamp_ms);
        put_le16(lean_value.bytes + 4, (uint16_t)lean.roll_cdeg);
        put_le16(lean_value.bytes + 6, (uint16_t)lean.pitch_cdeg);
        lean_value.bytes[8] = lean.aiding;
        lean_value.available = true;
        ble_gatts_chr_updated(lean_value.handle);
    }
    ble_calibration_status_t calibration;
    if (xQueueReceive(calibration_status_queue, &calibration, 0) == pdTRUE) {
        put_le32(calibration_value.bytes, calibration.timestamp_ms);
        put_le16(calibration_value.bytes + 4, (uint16_t)calibration.roll_cdeg);
        put_le16(calibration_value.bytes + 6, (uint16_t)calibration.pitch_cdeg);
        put_le16(calibration_value.bytes + 8, (uint16_t)calibration.yaw_cdeg);
        calibration_value.bytes[10] = (uint8_t)calibration.state;
        calibration_value.available = true;
        ble_gatts_chr_updated(calibration_value.handle);
    }
    ble_gyro_calibration_status_t gyro;
    if (xQueueReceive(gyro_calibration_status_queue, &gyro, 0) == pdTRUE) {
        put_le32(gyro_calibration_value.bytes, gyro.timestamp_ms);
        for (unsigned axis = 0; axis < 3; ++axis) {
            gyro_calibration_value.bytes[4 + axis] = gyro.gain[axis];
        }
        gyro_calibration_value.bytes[7] = gyro.state;
        gyro_calibration_value.bytes[8] = gyro.trim_applied ? 1 : 0;
        gyro_calibration_value.available = true;
        ble_gatts_chr_updated(gyro_calibration_value.handle);
    }
    ble_foc_status_t foc;
    if (xQueueReceive(foc_status_queue, &foc, 0) == pdTRUE) {
        put_le32(foc_value.bytes, foc.timestamp_ms);
        for (unsigned axis = 0; axis < 3; ++axis) {
            foc_value.bytes[4 + axis] = (uint8_t)foc.accel[axis];
            put_le16(foc_value.bytes + 7 + 2 * axis, (uint16_t)foc.gyro[axis]);
        }
        foc_value.bytes[13] = foc.state;
        foc_value.bytes[14] = foc.applied ? 1 : 0;
        foc_value.available = true;
        ble_gatts_chr_updated(foc_value.handle);
    }
    ble_battery_sample_t battery;
    if (xQueueReceive(battery_queue, &battery, 0) == pdTRUE) {
        put_le32(battery_value.bytes, battery.timestamp_ms);
        put_le16(battery_value.bytes + 4, battery.millivolts);
        battery_value.bytes[6] = battery.valid ? 1 : 0;
        battery_value.available = true;
        ble_gatts_chr_updated(battery_value.handle);
    }
#endif
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &can_publish_event);
#endif
}

/**
 * @brief Post one publish event from the ESP Timer task.
 * @param arg Pending event to dispatch on the NimBLE host task.
 */
static void schedule_publish(void *arg) {
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), arg);
}

static int on_gap_event(struct ble_gap_event *event, void *arg);

/** Advertise the telemetry service and device name. */
static void advertise(void) {
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &service_uuid,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
#ifdef CONFIG_MT07_BLE_PROFILE_STREET
    struct ble_hs_adv_fields response = {
        .name = (const uint8_t *)CONFIG_MT07_BLE_DEVICE_NAME,
        .name_len = sizeof(CONFIG_MT07_BLE_DEVICE_NAME) - 1,
        .name_is_complete = 1,
    };
#endif
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    int result = ble_gap_adv_set_fields(&fields);
#ifdef CONFIG_MT07_BLE_PROFILE_STREET
    if (result == 0) {
        result = ble_gap_adv_rsp_set_fields(&response);
    }
#endif
    if (result == 0) {
        result = ble_gap_adv_start(address_type, NULL, BLE_HS_FOREVER, &params, on_gap_event, NULL);
    }
    if (result != 0) {
        ESP_LOGE(TAG, "Advertising failed (%d)", result);
    } else {
        ESP_LOGI(TAG, "Advertising as %s", CONFIG_MT07_BLE_DEVICE_NAME);
    }
}

/**
 * @brief Handle connections and restore advertising when the link closes.
 * @param event GAP event supplied by NimBLE.
 * @param arg Unused callback argument.
 * @return Zero to accept the event.
 */
static int on_gap_event(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            advertise();
        } else {
            atomic_store(&connected, true);
            ESP_LOGI(TAG, "Phone connected");
            struct ble_gap_upd_params preferred = {
                .itvl_min = BLE_GAP_CONN_ITVL_MS(15),
                .itvl_max = BLE_GAP_CONN_ITVL_MS(30),
                .supervision_timeout = 400, // 4 seconds in 10 ms units.
            };
#ifdef CONFIG_MT07_OTA
            if (maintenance_active()) {
                preferred.itvl_min = 6;  // 7.5 ms, in 1.25 ms units
                preferred.itvl_max = 12;
                uint16_t conn = event->connect.conn_handle;
                ble_gap_set_data_len(conn, 251, 2120);
                // Allow both 1M and 2M, subject to central support.
                ble_gap_set_prefered_le_phy(conn, 3, 3, 0);
            }
#endif
            int result = ble_gap_update_params(event->connect.conn_handle, &preferred);
            if (result != 0) {
                ESP_LOGI(TAG, "Connection interval request was not queued (%d)", result);
            }
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
#ifdef CONFIG_MT07_OTA
        maintenance_disconnect();
#endif
        atomic_store(&connected, false);
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
        can_capture.subscribe(event->disconnect.conn.conn_handle, false);
#endif
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == can_value_handle) {
            can_capture.subscribe(event->subscribe.conn_handle, event->subscribe.cur_notify);
        }
        break;
#endif
    default:
        break;
    }
    return 0;
}

/** Select the BLE address and start advertising and periodic publishing. */
static void on_host_sync(void) {
    int result = ble_hs_id_infer_auto(0, &address_type);
    if (result != 0) {
        ESP_LOGE(TAG, "Could not select a BLE address (%d)", result);
        return;
    }
    advertise();
    esp_err_t err = esp_timer_start_periodic(publish_timer, PUBLISH_INTERVAL_US);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Could not start the publish timer (%s)", esp_err_to_name(err));
    }
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
    err = esp_timer_start_periodic(engine_publish_timer, ENGINE_PUBLISH_INTERVAL_US);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Could not start the engine publish timer (%s)", esp_err_to_name(err));
    }
#endif
}

/**
 * @brief Stop publishing until the host synchronizes again.
 * @param reason NimBLE reset reason.
 */
static void on_host_reset(int reason) {
    atomic_store(&connected, false);
    esp_timer_stop(publish_timer);
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
    esp_timer_stop(engine_publish_timer);
#endif
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    can_capture.stop();
#endif
    ESP_LOGW(TAG, "NimBLE host reset (%d)", reason);
}

/**
 * @brief Run the NimBLE event loop on its dedicated task.
 * @param arg Unused task argument.
 */
static void run_host(void *arg) {
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_telemetry_submit_imu(const bmi270_sample_t *sample) {
#ifdef CONFIG_MT07_BLE_RAW_IMU
    xQueueOverwrite(imu_queue, sample);
#else
    (void)sample;
#endif
}

void ble_telemetry_submit_gps(const gps_sample_t *sample) {
    xQueueOverwrite(gps_queue, sample);
}

#ifdef CONFIG_MT07_PROJECT_ATTITUDE
void ble_telemetry_submit_lean(const ble_lean_sample_t *sample) {
    xQueueOverwrite(lean_queue, sample);
}

bool ble_telemetry_submit_vehicle_from_isr(const vehicle_can_sample_t *sample) {
    BaseType_t woken = pdFALSE;
    xQueueOverwriteFromISR(vehicle_queue, sample, &woken);
    return woken == pdTRUE;
}

void ble_telemetry_submit_brake_input(float forward_m_s2, bool valid) {
    const brake_input_t input = {
        .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000),
        .forward_m_s2 = forward_m_s2,
        .valid = valid,
    };
    xQueueOverwrite(brake_input_queue, &input);
}

bool ble_telemetry_take_calibration_request(void) {
    uint8_t command;
    return xQueueReceive(calibration_requests, &command, 0) == pdTRUE;
}

void ble_telemetry_submit_calibration(const ble_calibration_status_t *status) {
    xQueueOverwrite(calibration_status_queue, status);
}

bool ble_telemetry_take_gyro_calibration_request(void) {
    uint8_t command;
    return xQueueReceive(gyro_calibration_requests, &command, 0) == pdTRUE;
}

void ble_telemetry_submit_gyro_calibration(const ble_gyro_calibration_status_t *status) {
    xQueueOverwrite(gyro_calibration_status_queue, status);
}

bool ble_telemetry_take_foc_request(void) {
    uint8_t command;
    return xQueueReceive(foc_requests, &command, 0) == pdTRUE;
}

void ble_telemetry_submit_foc(const ble_foc_status_t *status) {
    xQueueOverwrite(foc_status_queue, status);
}

void ble_telemetry_submit_battery(const ble_battery_sample_t *sample) {
    xQueueOverwrite(battery_queue, sample);
}
#endif

esp_err_t ble_telemetry_start(const ble_telemetry_can_hooks_t *can_hooks) {
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    if (!can_hooks || !can_hooks->init || !can_hooks->subscribe ||
        !can_hooks->stop || !can_hooks->publish) {
        return ESP_ERR_INVALID_ARG;
    }
    can_capture = *can_hooks;
#else
    (void)can_hooks;
#endif

#ifdef CONFIG_MT07_BLE_RAW_IMU
    imu_queue = xQueueCreate(1, sizeof(bmi270_sample_t));
    if (!imu_queue) {
        return ESP_ERR_NO_MEM;
    }
#endif
    gps_queue = xQueueCreate(1, sizeof(gps_sample_t));
    if (!gps_queue) {
        return ESP_ERR_NO_MEM;
    }
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
    lean_queue = xQueueCreate(1, sizeof(ble_lean_sample_t));
    vehicle_queue = xQueueCreate(1, sizeof(vehicle_can_sample_t));
    brake_input_queue = xQueueCreate(1, sizeof(brake_input_t));
    calibration_status_queue = xQueueCreate(1, sizeof(ble_calibration_status_t));
    calibration_requests = xQueueCreate(1, sizeof(uint8_t));
    gyro_calibration_status_queue = xQueueCreate(1, sizeof(ble_gyro_calibration_status_t));
    gyro_calibration_requests = xQueueCreate(1, sizeof(uint8_t));
    foc_status_queue = xQueueCreate(1, sizeof(ble_foc_status_t));
    foc_requests = xQueueCreate(1, sizeof(uint8_t));
    battery_queue = xQueueCreate(1, sizeof(ble_battery_sample_t));
    if (!lean_queue || !vehicle_queue || !brake_input_queue || !calibration_status_queue || !calibration_requests ||
        !gyro_calibration_status_queue || !gyro_calibration_requests || !foc_status_queue || !foc_requests || !battery_queue) {
        return ESP_ERR_NO_MEM;
    }
#endif

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        return err;
    }
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    err = can_capture.init();
    if (err != ESP_OK) {
        return err;
    }
#endif
#ifndef CONFIG_MT07_BLE_TX_POWER_CONTROLLER
#if defined(CONFIG_MT07_BLE_TX_POWER_LOW)
    const esp_power_level_t power = ESP_PWR_LVL_N12;
#elif defined(CONFIG_MT07_BLE_TX_POWER_MEDIUM)
    const esp_power_level_t power = ESP_PWR_LVL_N0;
#else
    const esp_power_level_t power = ESP_PWR_LVL_P9;
#endif
    err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_DEFAULT, 0, power);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Could not set BLE transmit power (%s)", esp_err_to_name(err));
    }
#endif
    ble_svc_gap_init();
    ble_svc_gatt_init();

    if (sizeof(CONFIG_MT07_BLE_DEVICE_NAME) < 2 || sizeof(CONFIG_MT07_BLE_DEVICE_NAME) > 30) {
        ESP_LOGE(TAG, "BLE device name must be 1 to 29 bytes");
        return ESP_ERR_INVALID_ARG;
    }
    if (ble_svc_gap_device_name_set(CONFIG_MT07_BLE_DEVICE_NAME) != 0 ||
        ble_gatts_count_cfg(services) != 0 || ble_gatts_add_svcs(services) != 0) {
        ESP_LOGE(TAG, "Could not register the BLE telemetry service");
        return ESP_FAIL;
    }

#ifdef CONFIG_MT07_OTA
    // Append after legacy services so existing handles remain stable.
    if (maintenance_register()) return ESP_FAIL;
#endif
    ble_npl_event_init(&publish_event, publish_samples, NULL);
#ifdef CONFIG_MT07_BLE_CAN_CAPTURE
    ble_npl_event_init(&can_publish_event, publish_can, NULL);
#endif
    esp_timer_create_args_t timer_config = {
        .callback = schedule_publish,
        .arg = &publish_event,
        .name = "ble_publish",
        .skip_unhandled_events = true,
    };
    err = esp_timer_create(&timer_config, &publish_timer);
    if (err != ESP_OK) {
        return err;
    }
#ifdef CONFIG_MT07_PROJECT_ATTITUDE
    ble_npl_event_init(&engine_publish_event, publish_engine, NULL);
    timer_config.arg = &engine_publish_event;
    timer_config.name = "ble_engine";
    err = esp_timer_create(&timer_config, &engine_publish_timer);
    if (err != ESP_OK) {
        esp_timer_delete(publish_timer);
        return err;
    }
#endif
    ble_hs_cfg.sync_cb = on_host_sync;
    ble_hs_cfg.reset_cb = on_host_reset;
    nimble_port_freertos_init(run_host);
    return ESP_OK;
}
