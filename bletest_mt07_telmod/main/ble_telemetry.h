/**
 * @file ble_telemetry.h
 * @brief Start the BLE service and submit samples from the sensor tasks.
 */

#pragma once

#include "bmi270_imu.h"
#include "esp_err.h"
#include "gps_ubx.h"
#include "sdkconfig.h"

/**
 * @brief Register the GATT service and start the NimBLE host task.
 *
 * Call once after NVS initialization and before starting the sensor tasks.
 *
 * @return ESP_OK on success or an ESP-IDF error on initialization failure.
 */
esp_err_t ble_telemetry_start(void);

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

#ifdef CONFIG_MT07_LEAN_FUSION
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
#endif
