/**
 * @file main.c
 * @brief Convert shared sensor samples into motorcycle coordinates and publish telemetry.
 */
#include <math.h>

#include "ble_telemetry.h"
#include "bmi270_imu.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gps_ubx.h"
#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

/**
 * @brief Logging tag for the telemetry application.
 */
static const char *TAG = "MT07";
/**
 * @brief Single-item queue delivering the latest GPS sample to the IMU task.
 */
static QueueHandle_t fusion_gps;
/**
 * @brief Attitude filter owned by the IMU task.
 */
static lean_ekf_t filter;
/**
 * @brief Rotation matrix from sensor axes to motorcycle axes.
 */
static float mount[3][3];

/**
 * @brief Submit a GPS sample to the EKF input queue and the BLE service.
 * @param sample Decoded UBX-NAV-PVT sample.
 */
static void on_gps(const gps_sample_t *sample) {
    xQueueOverwrite(fusion_gps, sample);
    ble_telemetry_submit_gps(sample);
}

/**
 * @brief Rotate and scale the sample, update the EKF, and publish lean and raw IMU.
 * @param sample Raw BMI270 sample.
 */
static void on_imu(const bmi270_sample_t *sample) {
    gps_sample_t gps;
    if (xQueueReceive(fusion_gps, &gps, 0) == pdTRUE) {
        const bool valid = gps.position_valid && gps.speed_accuracy_mm_s <= 500;
        lean_ekf_gps(&filter, gps.timestamp_ms, gps.epoch_ms, gps.north_mm_s * 0.001f,
                     gps.east_mm_s * 0.001f, valid);
    }

    float accel[3], gyro[3];
    lean_imu_to_body(mount, sample->accel, sample->gyro, accel, gyro);

    lean_estimate_t estimate;
    ble_lean_sample_t output = {.timestamp_ms = sample->timestamp_ms};
    if (lean_ekf_update(&filter, sample->timestamp_ms, accel, gyro, &estimate)) {
        output.roll_cdeg = (int16_t)lroundf(estimate.roll_rad * (100.0f / LEAN_DEG_TO_RAD));
        output.pitch_cdeg = (int16_t)lroundf(estimate.pitch_rad * (100.0f / LEAN_DEG_TO_RAD));
        output.aiding = (uint8_t)estimate.aiding;
    }
    ble_telemetry_submit_lean(&output);
    ble_telemetry_submit_imu(sample);
}

/**
 * @brief Verify the BMI270 and run the IMU sampling task.
 * @param arg Unused task argument.
 */
static void run_imu(void *arg) {
    (void)arg;
    esp_err_t err = bmi270_test_connection();
    if (err == ESP_OK) {
        err = bmi270_stream_samples(NULL, on_imu);
    }
    ESP_LOGE(TAG, "IMU sampling stopped (%s)", esp_err_to_name(err));
    vTaskDelete(NULL);
}

/**
 * @brief Run the UBX NAV-PVT receiver task.
 * @param arg Unused task argument.
 */
static void run_gps(void *arg) {
    (void)arg;
    esp_err_t err = gps_stream_samples(NULL, on_gps);
    ESP_LOGE(TAG, "GPS sampling stopped (%s)", esp_err_to_name(err));
    vTaskDelete(NULL);
}

/**
 * @brief Start NimBLE, the GPS queue, and both sensor tasks.
 */
void app_main(void) {
    ESP_ERROR_CHECK(nvs_flash_init());
    lean_mount_rotation(mount, CONFIG_MT07_IMU_MOUNT_ROLL, CONFIG_MT07_IMU_MOUNT_PITCH,
                        CONFIG_MT07_IMU_MOUNT_YAW);
    fusion_gps = xQueueCreate(1, sizeof(gps_sample_t));
    ESP_ERROR_CHECK(fusion_gps ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ble_telemetry_start());

    if (xTaskCreate(run_imu, "lean_imu", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the IMU task");
    }
    if (xTaskCreate(run_gps, "lean_gps", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the GPS task");
    }
}
