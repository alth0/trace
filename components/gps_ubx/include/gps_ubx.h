/**
 * @file gps_ubx.h
 * @brief FOXEER M10Q-250 GNSS hardware test.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "gps_sample.h"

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
