/**
 * @file ble_telemetry.h
 * @brief Start the BLE service and submit samples from the sensor tasks.
 */

#pragma once

#include "bmi270_imu.h"
#include "esp_err.h"
#include "gps_ubx.h"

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
