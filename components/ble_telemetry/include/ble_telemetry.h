/**
 * @file ble_telemetry.h
 * @brief Start the BLE service and submit samples from the sensor tasks.
 */

#pragma once

#include "bmi270_imu.h"
#include "esp_err.h"
#include "gps_ubx.h"
#include "sdkconfig.h"
#include "vehicle_telemetry.h"

/** Application callbacks for the optional CAN notification characteristic. */
typedef struct {
    esp_err_t (*init)(void);                            /**< Prepare capture before GATT starts. */
    void (*subscribe)(uint16_t connection, bool enabled); /**< Handle subscription changes. */
    void (*stop)(void);                                 /**< Stop capture on host reset. */
    void (*publish)(uint16_t value_handle);             /**< Publish from the NimBLE host task. */
} ble_telemetry_can_hooks_t;

/**
 * @brief Register the GATT service and start the NimBLE host task.
 *
 * Call once after NVS initialization and before starting the sensor tasks.
 *
 * @param can_hooks Capture callbacks when CAN telemetry is enabled, or NULL
 *                  when it is disabled. The service copies the callbacks.
 * @return ESP_OK on success or an ESP-IDF error on initialization failure.
 */
esp_err_t ble_telemetry_start(const ble_telemetry_can_hooks_t *can_hooks);

/** Whether a BLE central is connected. Does not imply recording. */
bool ble_telemetry_connected(void);

/**
 * @brief Replace the pending IMU sample with a newer one.
 * @param sample Sample to copy into the BLE service queue.
 */
void ble_telemetry_submit_imu(const bmi270_sample_t *sample);

/**
 * @brief Replace the pending GPS sample with a newer one.
 * @param sample Sample to copy into the BLE service queue.
 */
void ble_telemetry_submit_gps(const gps_sample_t *sample);

#ifdef CONFIG_MT07_PROJECT_ATTITUDE
/** Lean measurement exposed by the telemetry firmware. */
typedef struct {
    uint32_t timestamp_ms; /**< Device uptime at the IMU sample. */
    int16_t roll_cdeg;     /**< Signed roll in hundredths of a degree. */
    int16_t pitch_cdeg;    /**< Signed pitch in hundredths of a degree. */
    uint8_t aiding;        /**< Aiding status, zero before initialization. */
} ble_lean_sample_t;

/**
 * @brief Replace the pending lean estimate.
 * @param sample Estimate to copy into the BLE service queue.
 */
void ble_telemetry_submit_lean(const ble_lean_sample_t *sample);

#define BLE_ENGINE_GEAR_UNKNOWN UINT8_MAX

/** Replace the pending CAN snapshot from the ISR. Returns true if a task was woken. */
bool ble_telemetry_submit_vehicle_from_isr(const vehicle_can_sample_t *sample);

/** Supply the latest grade-compensated forward acceleration from the IMU task. */
void ble_telemetry_submit_brake_input(float forward_m_s2, bool valid);

/** Mounting calibration states sent to the companion app. */
typedef enum {
    BLE_CALIBRATION_IDLE,
    BLE_CALIBRATION_COLLECTING,
    BLE_CALIBRATION_INITIALIZING,
    BLE_CALIBRATION_READY,
    BLE_CALIBRATION_REJECTED,
} ble_calibration_state_t;

/** Calibration state and currently applied mounting angles. */
typedef struct {
    uint32_t timestamp_ms; /**< Device uptime of the state change. */
    int16_t roll_cdeg;     /**< Applied roll offset in hundredths of a degree. */
    int16_t pitch_cdeg;    /**< Applied pitch offset in hundredths of a degree. */
    int16_t yaw_cdeg;      /**< Configured yaw offset in hundredths of a degree. */
    ble_calibration_state_t state; /**< Current calibration state. */
} ble_calibration_status_t;

/** Consume a remote calibration request on the IMU task. */
bool ble_telemetry_take_calibration_request(void);

/** Publish calibration status from the IMU task. */
void ble_telemetry_submit_calibration(const ble_calibration_status_t *status);

/** Gyroscope sensitivity trim request/status, separate from mounting tare. */
typedef enum {
    BLE_GYRO_FACTORY,
    BLE_GYRO_CHECKING,
    BLE_GYRO_RETRIMMING,
    BLE_GYRO_SAVED,
    BLE_GYRO_REJECTED,
    BLE_GYRO_RESTORED,
} ble_gyro_calibration_state_t;

typedef struct {
    uint32_t timestamp_ms;
    uint8_t gain[3];
    ble_gyro_calibration_state_t state;
    bool trim_applied;
} ble_gyro_calibration_status_t;

bool ble_telemetry_take_gyro_calibration_request(void);
void ble_telemetry_submit_gyro_calibration(const ble_gyro_calibration_status_t *status);

typedef enum {
    BLE_FOC_IDLE,
    BLE_FOC_CHECKING,
    BLE_FOC_RUNNING,
    BLE_FOC_SAVED,
    BLE_FOC_REJECTED,
    BLE_FOC_RESTORED,
    BLE_FOC_NEEDS_CRT,
} ble_foc_state_t;

/** Hardware offset values in sensor register units, independent of mounting tare. */
typedef struct {
    uint32_t timestamp_ms;
    int8_t accel[3];
    int16_t gyro[3];
    ble_foc_state_t state;
    bool applied;
} ble_foc_status_t;

bool ble_telemetry_take_foc_request(void);
void ble_telemetry_submit_foc(const ble_foc_status_t *status);

/** Battery voltage after calibrated ADC conversion and voltage-divider scaling. */
typedef struct {
    uint32_t timestamp_ms;
    uint16_t millivolts;
    bool valid;
} ble_battery_sample_t;

void ble_telemetry_submit_battery(const ble_battery_sample_t *sample);
#endif
