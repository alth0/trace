#include "gyro_trim_storage.h"

#include <string.h>

#include "nvs.h"

static const char trim_namespace[] = "gyro_trim";
static const char legacy_trim_key[] = "gain_v1";
static const char calibration_key[] = "calibration_v2";

static bool trim_valid(const bmi270_gyro_trim_t *trim) {
    return trim->gain[0] <= 0x7f && trim->gain[1] <= 0x7f && trim->gain[2] <= 0x7f;
}

static bool record_valid(const imu_calibration_record_t *record) {
    return trim_valid(&record->gyro) && record->foc_valid <= 1 &&
           !(record->foc.offsets[6] & 0xC0u);
}

esp_err_t imu_calibration_storage_load(imu_calibration_record_t *record) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(trim_namespace, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    imu_calibration_record_t stored = {0};
    size_t size = sizeof(stored);
    err = nvs_get_blob(handle, calibration_key, &stored, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        size = sizeof(stored.gyro);
        err = nvs_get_blob(handle, legacy_trim_key, &stored.gyro, &size);
        if (err == ESP_OK && size != sizeof(stored.gyro)) {
            err = ESP_ERR_INVALID_SIZE;
        }
        size = sizeof(stored);
    }
    nvs_close(handle);
    if (err == ESP_OK && (size != sizeof(stored) || !record_valid(&stored))) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        *record = stored;
    }
    return err;
}

esp_err_t imu_calibration_storage_save(const imu_calibration_record_t *record) {
    if (!record_valid(record)) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(trim_namespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    imu_calibration_record_t previous;
    size_t size = sizeof(previous);
    if (nvs_get_blob(handle, calibration_key, &previous, &size) == ESP_OK &&
        size == sizeof(previous) && memcmp(&previous, record, sizeof(previous)) == 0) {
        nvs_close(handle);
        return ESP_OK;
    }
    err = nvs_set_blob(handle, calibration_key, record, sizeof(*record));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}
