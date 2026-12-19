#include "gyro_trim_storage.h"

#include <string.h>

#include "nvs.h"

static const char trim_namespace[] = "gyro_trim";
static const char trim_key[] = "gain_v1";

static bool trim_valid(const bmi270_gyro_trim_t *trim) {
    return trim->gain[0] <= 0x7f && trim->gain[1] <= 0x7f && trim->gain[2] <= 0x7f;
}

esp_err_t gyro_trim_storage_load(bmi270_gyro_trim_t *trim) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(trim_namespace, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    bmi270_gyro_trim_t stored;
    size_t size = sizeof(stored);
    err = nvs_get_blob(handle, trim_key, &stored, &size);
    nvs_close(handle);
    if (err == ESP_OK && (size != sizeof(stored) || !trim_valid(&stored))) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        *trim = stored;
    }
    return err;
}

esp_err_t gyro_trim_storage_save(const bmi270_gyro_trim_t *trim) {
    if (!trim_valid(trim)) {
        return ESP_ERR_INVALID_ARG;
    }
    bmi270_gyro_trim_t previous;
    if (gyro_trim_storage_load(&previous) == ESP_OK &&
        memcmp(previous.gain, trim->gain, sizeof(trim->gain)) == 0) {
        return ESP_OK;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(trim_namespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(handle, trim_key, trim, sizeof(*trim));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}
