/**
 * @file gps_ubx.h
 * @brief FOXEER M10Q-250 GNSS hardware test.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/** Decoded u-blox NAV-PVT sample in its native integer units. */
typedef struct {
    uint32_t timestamp_ms;  /**< Device uptime in milliseconds. */
    uint32_t epoch_ms;      /**< GPS time of week at the navigation epoch, in milliseconds. */
    int32_t north_mm_s;     /**< North velocity in millimeters per second. */
    int32_t east_mm_s;      /**< East velocity in millimeters per second. */
    uint32_t speed_accuracy_mm_s; /**< Receiver's speed accuracy estimate. */
    int32_t latitude_e7;    /**< Latitude in 10^-7 degrees. */
    int32_t longitude_e7;   /**< Longitude in 10^-7 degrees. */
    int32_t altitude_mm;    /**< Altitude above mean sea level in millimeters. */
    int32_t speed_mm_s;     /**< Ground speed in millimeters per second. */
    uint8_t fix_type;       /**< UBX fix type. */
    uint8_t satellites;     /**< Satellites used in the solution. */
    bool position_valid;   /**< The UBX solution has valid position data. */
} gps_sample_t;

/**
 * @brief Configure GPS streaming and deliver validated UBX-NAV-PVT samples.
 *
 * The telemetry firmware probes the configured UART and applies a receiver profile
 * in RAM and BBR by default. Stock telemetry uses 230400 baud, NAV-PVT at
 * 10 Hz and NAV-SAT at 2 Hz. The BLE
 * sensor test uses its configured baud rate and enables NAV-PVT in RAM.
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each reported navigation sample.
 * @return ESP_OK when stopped, or an ESP-IDF error.
 */
esp_err_t gps_stream_samples(bool (*stop_requested)(void),
                             void (*on_sample)(const gps_sample_t *));

/**
 * @brief Poll the FOXEER M10Q-250 for UBX navigation data and log the results.
 * @param stop_requested Callback that returns true on the next FUNC press.
 * @return ESP_OK after a requested stop, or an ESP-IDF UART error.
 */
esp_err_t gps_run_test(bool (*stop_requested)(void));
