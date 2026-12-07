/**
 * @file main.c
 * @brief Convert shared sensor samples into motorcycle coordinates and publish telemetry.
 */
#include <math.h>

#include "ble_telemetry.h"
#include "bmi270_imu.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gps_ubx.h"
#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "lean_mount_calibration.h"
#include "lean_mount_storage.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

/** Active-low FUNC input on the MT-07 board. */
#define FUNC_BUTTON_GPIO GPIO_NUM_14
/** Active-high status LED on the MT-07 board. */
#define STAT_LED_GPIO GPIO_NUM_21
/** Time a button edge must remain stable before it is accepted. */
#define FUNC_DEBOUNCE_MS 30u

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
/** Mounting calibration owned by the IMU task. */
static lean_mount_calibration_t calibration;
/** Keep STAT on until the EKF has initialized in the new frame. */
static bool calibration_reinitializing;
/** Status and applied offsets reported by the companion app. */
static ble_calibration_status_t calibration_status = {.yaw_cdeg = CONFIG_MT07_IMU_MOUNT_YAW * 100};

/**
 * @brief Apply the tilt at the same precision used by NVS and BLE.
 * @param[in] offsets Tilt angles to use with the configured yaw.
 */
static void apply_mount(const lean_mount_offsets_t *offsets) {
    calibration_status.roll_cdeg = offsets->roll_cdeg;
    calibration_status.pitch_cdeg = offsets->pitch_cdeg;
    lean_mount_rotation(mount, offsets->roll_cdeg * 0.01f, offsets->pitch_cdeg * 0.01f,
                        CONFIG_MT07_IMU_MOUNT_YAW);
}

/** Load the tilt saved by FUNC or BLE, using menuconfig defaults on a missing or invalid record. */
static void restore_mount(void) {
    lean_mount_offsets_t offsets = {
        .roll_cdeg = CONFIG_MT07_IMU_MOUNT_ROLL * 100,
        .pitch_cdeg = CONFIG_MT07_IMU_MOUNT_PITCH * 100,
    };
    const esp_err_t err = lean_mount_storage_load(&offsets);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Restored mount calibration. Replay with --mount %.2f %.2f %d",
                 offsets.roll_cdeg * 0.01f, offsets.pitch_cdeg * 0.01f, CONFIG_MT07_IMU_MOUNT_YAW);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "Could not load mount calibration (%s). Using configured angles",
                 esp_err_to_name(err));
    }
    apply_mount(&offsets);
}

/**
 * @brief Report a mounting calibration transition.
 * @param timestamp_ms Device uptime of the state change.
 * @param state New calibration state.
 */
static void report_calibration(uint32_t timestamp_ms, ble_calibration_state_t state) {
    calibration_status.timestamp_ms = timestamp_ms;
    calibration_status.state = state;
    ble_telemetry_submit_calibration(&calibration_status);
}

/**
 * @brief End a rejected calibration and report the existing offsets.
 * @param timestamp_ms Device uptime of the rejection.
 */
static void reject_calibration(uint32_t timestamp_ms) {
    gpio_set_level(STAT_LED_GPIO, 0);
    report_calibration(timestamp_ms, BLE_CALIBRATION_REJECTED);
}

/**
 * @brief Check GPIO and report one event per debounced FUNC release.
 * @param[in] now_ms Device uptime in milliseconds.
 * @return True when FUNC has been pressed and released.
 */
static bool func_released(uint32_t now_ms) {
    static bool raw_pressed;
    static bool stable_pressed;
    static uint32_t edge_ms;
    const bool pressed = gpio_get_level(FUNC_BUTTON_GPIO) == 0;
    if (pressed != raw_pressed) {
        raw_pressed = pressed;
        edge_ms = now_ms;
    }
    if (raw_pressed != stable_pressed && now_ms - edge_ms >= FUNC_DEBOUNCE_MS) {
        stable_pressed = raw_pressed;
        return !stable_pressed;
    }
    return false;
}

/**
 * @brief Process a FUNC or BLE request and apply a successfully measured mounting tilt.
 * @param[in] sample Raw BMI270 sample.
 */
static void update_mount_calibration(const bmi270_sample_t *sample) {
    const bool local_request = func_released(sample->timestamp_ms);
    const bool remote_request = ble_telemetry_take_calibration_request();
    if ((local_request || remote_request) && !calibration.active && !calibration_reinitializing) {
        lean_mount_calibration_start(&calibration, sample->timestamp_ms);
        calibration_reinitializing = false;
        gpio_set_level(STAT_LED_GPIO, 1);
        report_calibration(sample->timestamp_ms, BLE_CALIBRATION_COLLECTING);
        ESP_LOGI(TAG, "Mount calibration started. Keep the motorcycle upright and still");
    }

    float angles[2];
    switch (lean_mount_calibration_sample(&calibration, sample->timestamp_ms, sample->accel,
                                          sample->gyro, filter.gps_moving, angles)) {
    case LEAN_MOUNT_READY: {
        const lean_mount_offsets_t offsets = {
            .roll_cdeg = (int16_t)lroundf(angles[0] * 100.0f),
            .pitch_cdeg = (int16_t)lroundf(angles[1] * 100.0f),
        };
        const esp_err_t err = lean_mount_storage_save(&offsets);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Could not save mount calibration (%s). Keeping previous offsets",
                     esp_err_to_name(err));
            reject_calibration(sample->timestamp_ms);
            break;
        }
        apply_mount(&offsets);
        lean_ekf_reset_attitude(&filter);
        calibration_reinitializing = true;
        report_calibration(sample->timestamp_ms, BLE_CALIBRATION_INITIALIZING);
        ESP_LOGI(TAG, "Mount calibration saved. Replay with --mount %.2f %.2f %d",
                 offsets.roll_cdeg * 0.01f, offsets.pitch_cdeg * 0.01f, CONFIG_MT07_IMU_MOUNT_YAW);
        break;
    }
    case LEAN_MOUNT_REJECTED:
        reject_calibration(sample->timestamp_ms);
        ESP_LOGW(TAG, "Mount calibration rejected due to motion or a sample gap");
        break;
    case LEAN_MOUNT_WAITING:
        break;
    }
}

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

    update_mount_calibration(sample);
    float accel[3], gyro[3];
    lean_imu_to_body(mount, sample->accel, sample->gyro, accel, gyro);

    lean_estimate_t estimate;
    ble_lean_sample_t output = {.timestamp_ms = sample->timestamp_ms};
    if (lean_ekf_update(&filter, sample->timestamp_ms, accel, gyro, &estimate)) {
        if (calibration_reinitializing) {
            calibration_reinitializing = false;
            gpio_set_level(STAT_LED_GPIO, 0);
            report_calibration(sample->timestamp_ms, BLE_CALIBRATION_READY);
        }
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
    gpio_set_level(STAT_LED_GPIO, 0);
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
    const gpio_config_t func_config = {
        .pin_bit_mask = 1ULL << FUNC_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const gpio_config_t stat_config = {
        .pin_bit_mask = 1ULL << STAT_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&func_config));
    ESP_ERROR_CHECK(gpio_config(&stat_config));
    ESP_ERROR_CHECK(gpio_set_level(STAT_LED_GPIO, 0));
    restore_mount();
    fusion_gps = xQueueCreate(1, sizeof(gps_sample_t));
    ESP_ERROR_CHECK(fusion_gps ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ble_telemetry_start(NULL));
    report_calibration(0, BLE_CALIBRATION_IDLE);

    if (xTaskCreate(run_imu, "lean_imu", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the IMU task");
    }
    if (xTaskCreate(run_gps, "lean_gps", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the GPS task");
    }
}
