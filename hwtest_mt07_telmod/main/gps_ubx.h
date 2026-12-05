/**
 * @file gps_ubx.h
 * @brief FOXEER M10Q-250 GNSS hardware test.
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

/**
 * @brief Poll the FOXEER M10Q-250 for UBX navigation data and log the results.
 * @param stop_requested Callback that returns true on the next FUNC press.
 * @return ESP_OK after a requested stop, or an ESP-IDF UART error.
 */
esp_err_t gps_run_test(bool (*stop_requested)(void));
