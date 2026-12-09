/**
 * @file lean_mount_storage.c
 * @brief Read and commit the persisted roll and pitch calibration.
 */
#include "lean_mount_storage.h"

#include <stdbool.h>

#include "nvs.h"
#include "sdkconfig.h"

/** NVS namespace for mounting calibration. */
static const char mount_namespace[] = CONFIG_MT07_STORAGE_MOUNT_NVS_NAMESPACE;
/** Versioned key for the roll/pitch pair. */
static const char tilt_key[] = "tilt_v1";

/**
 * @brief Check the range of angles derived from the stationary gravity vector.
 * @param[in] offsets Angles to validate.
 * @return True for roll within 180 degrees and pitch within 90 degrees.
 */
static bool offsets_valid(const lean_mount_offsets_t *offsets) {
    return offsets->roll_cdeg >= -18000 && offsets->roll_cdeg <= 18000 &&
           offsets->pitch_cdeg >= -9000 && offsets->pitch_cdeg <= 9000;
}

/**
 * @brief Read the tilt from an open NVS namespace.
 * @param handle Open NVS namespace.
 * @param[out] offsets Destination for a validated record.
 * @return ESP_OK or an NVS or record validation error.
 */
static esp_err_t read_offsets(nvs_handle_t handle, lean_mount_offsets_t *offsets) {
    lean_mount_offsets_t stored;
    size_t size = sizeof(stored);
    esp_err_t err = nvs_get_blob(handle, tilt_key, &stored, &size);
    if (err != ESP_OK) {
        return err;
    }
    if (size != sizeof(stored)) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!offsets_valid(&stored)) {
        return ESP_ERR_INVALID_ARG;
    }
    *offsets = stored;
    return ESP_OK;
}

esp_err_t lean_mount_storage_load(lean_mount_offsets_t *offsets) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(mount_namespace, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        err = read_offsets(handle, offsets);
        nvs_close(handle);
    }
    return err;
}

esp_err_t lean_mount_storage_save(const lean_mount_offsets_t *offsets) {
    if (!offsets_valid(offsets)) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(mount_namespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    lean_mount_offsets_t previous;
    if (read_offsets(handle, &previous) != ESP_OK ||
        previous.roll_cdeg != offsets->roll_cdeg || previous.pitch_cdeg != offsets->pitch_cdeg) {
        err = nvs_set_blob(handle, tilt_key, offsets, sizeof(*offsets));
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
    }
    nvs_close(handle);
    return err;
}
