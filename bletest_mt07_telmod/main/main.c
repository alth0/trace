/**
 * @file main.c
 * @brief Initialize BLE and run the board's two sensor tasks.
 */

#include "ble_telemetry.h"

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

/** Logging tag for startup and sensor task errors. */
static const char *TAG = "BLE_TEST";

/**
 * @brief Check the BMI270 and submit its samples to the BLE service.
 * @param arg Unused task argument.
 */
static void run_imu(void *arg) {
    (void)arg;
    esp_err_t err = bmi270_test_connection();
    if (err == ESP_OK) {
        err = bmi270_stream_samples(NULL, ble_telemetry_submit_imu);
    }
    ESP_LOGE(TAG, "IMU sampling stopped (%s)", esp_err_to_name(err));
    vTaskDelete(NULL);
}

/**
 * @brief Poll the GPS and submit its samples to the BLE service.
 * @param arg Unused task argument.
 */
static void run_gps(void *arg) {
    (void)arg;
    esp_err_t err = gps_stream_samples(NULL, ble_telemetry_submit_gps);
    ESP_LOGE(TAG, "GPS sampling stopped (%s)", esp_err_to_name(err));
    vTaskDelete(NULL);
}

/** @brief Initialize NVS and NimBLE before starting the sensor tasks. */
void app_main(void) {
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(ble_telemetry_start());

    if (xTaskCreate(run_imu, "ble_imu", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the IMU task");
    }
    if (xTaskCreate(run_gps, "ble_gps", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the GPS task");
    }
}
