/**
 * @file lean_mount_storage.h
 * @brief Store the measured mounting tilt in ESP32 NVS.
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"

/** Mounting tilt stored together as one versioned NVS value. */
typedef struct {
    int16_t roll_cdeg;  /**< Sensor-to-motorcycle roll in hundredths of a degree. */
    int16_t pitch_cdeg; /**< Sensor-to-motorcycle pitch in hundredths of a degree. */
} lean_mount_offsets_t;

/**
 * @brief Read the saved tilt without changing the destination on failure.
 * @param[out] offsets Destination for validated offsets.
 * @return ESP_OK, ESP_ERR_NVS_NOT_FOUND, or an NVS or validation error.
 */
esp_err_t lean_mount_storage_load(lean_mount_offsets_t *offsets);

/**
 * @brief Commit a changed pair of measured angles to NVS.
 * @param[in] offsets Tilt to store.
 * @return ESP_OK if the pair is already saved or the commit succeeds.
 */
esp_err_t lean_mount_storage_save(const lean_mount_offsets_t *offsets);
