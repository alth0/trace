/**
 * @file main.c
 * @brief Convert shared sensor samples into motorcycle coordinates and publish telemetry.
 */
#include <inttypes.h>
#include <math.h>

#include "battery_voltage.h"
#include "ble_telemetry.h"
#include "bmi270_imu.h"
#include "engine_can.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gps_ubx.h"
#include "gyro_trim_storage.h"
#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "lean_mount_calibration.h"
#include "lean_mount_storage.h"
#include "mt07_board_io.h"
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
/** Mounting calibration owned by the IMU task. */
static lean_mount_calibration_t calibration;
/** Keep STAT on until the EKF has initialized in the new frame. */
static bool calibration_reinitializing;
/** Status and applied offsets reported by the companion app. */
static ble_calibration_status_t calibration_status = {.yaw_cdeg = CONFIG_MT07_IMU_MOUNT_YAW_DEG * 100};
/** Stationary checks and sensitivity trim for the separate gyro calibration action. */
static lean_mount_calibration_t gyro_stationary;
static bmi270_gyro_trim_t gyro_trim;
static bool gyro_trim_applied;
static bool gyro_crt_requested;
static bool gyro_report_pending;
static ble_gyro_calibration_state_t gyro_resume_state;

static void report_gyro(uint32_t timestamp_ms, ble_gyro_calibration_state_t state) {
    const ble_gyro_calibration_status_t status = {
        .timestamp_ms = timestamp_ms,
        .gain = {gyro_trim.gain[0], gyro_trim.gain[1], gyro_trim.gain[2]},
        .state = state,
        .trim_applied = gyro_trim_applied,
    };
    ble_telemetry_submit_gyro_calibration(&status);
}

/**
 * @brief Apply the tilt at the same precision used by NVS and BLE.
 * @param[in] offsets Tilt angles to use with the configured yaw.
 */
static void apply_mount(const lean_mount_offsets_t *offsets) {
    calibration_status.roll_cdeg = offsets->roll_cdeg;
    calibration_status.pitch_cdeg = offsets->pitch_cdeg;
    lean_mount_rotation(mount, offsets->roll_cdeg * 0.01f, offsets->pitch_cdeg * 0.01f,
                        CONFIG_MT07_IMU_MOUNT_YAW_DEG);
}

/** Load the tilt saved by FUNC or BLE, using menuconfig defaults on a missing or invalid record. */
static void restore_mount(void) {
    lean_mount_offsets_t offsets = {
        .roll_cdeg = CONFIG_MT07_IMU_MOUNT_ROLL_DEG * 100,
        .pitch_cdeg = CONFIG_MT07_IMU_MOUNT_PITCH_DEG * 100,
    };
    const esp_err_t err = lean_mount_storage_load(&offsets);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Restored mount calibration. Replay with --mount %.2f %.2f %d",
                 offsets.roll_cdeg * 0.01f, offsets.pitch_cdeg * 0.01f, CONFIG_MT07_IMU_MOUNT_YAW_DEG);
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
    mt07_stat_set(false);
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
    const bool pressed = mt07_func_active();
    if (pressed != raw_pressed) {
        raw_pressed = pressed;
        edge_ms = now_ms;
    }
    if (raw_pressed != stable_pressed && now_ms - edge_ms >= CONFIG_MT07_BOARD_FUNC_DEBOUNCE_MS) {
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
    if (gyro_stationary.active || gyro_crt_requested) {
        if (remote_request) {
            report_calibration(sample->timestamp_ms, BLE_CALIBRATION_REJECTED);
        }
        return;
    }
    if ((local_request || remote_request) && !calibration.active && !calibration_reinitializing) {
        lean_mount_calibration_start(&calibration, sample->timestamp_ms);
        calibration_reinitializing = false;
        mt07_stat_set(true);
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
                 offsets.roll_cdeg * 0.01f, offsets.pitch_cdeg * 0.01f, CONFIG_MT07_IMU_MOUNT_YAW_DEG);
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

/** Require stationary data before suspending sampling for a requested gyro CRT. */
static void update_gyro_calibration(const bmi270_sample_t *sample) {
    if (gyro_report_pending) {
        gyro_report_pending = false;
        mt07_stat_set(false);
        report_gyro(sample->timestamp_ms, gyro_resume_state);
    }
    if (ble_telemetry_take_gyro_calibration_request() && !gyro_stationary.active) {
        if (calibration.active || calibration_reinitializing) {
            report_gyro(sample->timestamp_ms, BLE_GYRO_REJECTED);
            return;
        }
        lean_mount_calibration_start(&gyro_stationary, sample->timestamp_ms);
        mt07_stat_set(true);
        report_gyro(sample->timestamp_ms, BLE_GYRO_CHECKING);
    }
    float unused_angles[2];
    switch (lean_mount_calibration_sample(&gyro_stationary, sample->timestamp_ms,
                                          sample->accel, sample->gyro, filter.gps_moving, unused_angles)) {
    case LEAN_MOUNT_READY:
        gyro_crt_requested = true;
        report_gyro(sample->timestamp_ms, BLE_GYRO_RETRIMMING);
        break;
    case LEAN_MOUNT_REJECTED:
        mt07_stat_set(false);
        report_gyro(sample->timestamp_ms, BLE_GYRO_REJECTED);
        ESP_LOGW(TAG, "Gyro calibration rejected due to motion or a sample gap");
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
        const bool valid = gps.position_valid && gps.speed_accuracy_mm_s <= CONFIG_MT07_GPS_MAX_SPEED_ERROR_MM_S;
        lean_ekf_gps(&filter, gps.timestamp_ms, gps.epoch_ms, gps.north_mm_s * 0.001f,
                     gps.east_mm_s * 0.001f, valid);
    }

    update_gyro_calibration(sample);
    update_mount_calibration(sample);
    if (gyro_crt_requested) {
        const ble_lean_sample_t unavailable = {.timestamp_ms = sample->timestamp_ms};
        ble_telemetry_submit_lean(&unavailable);
        return;
    }
    float accel[3], gyro[3];
    lean_imu_to_body(mount, sample->accel, sample->gyro, accel, gyro);

    lean_estimate_t estimate;
    ble_lean_sample_t output = {.timestamp_ms = sample->timestamp_ms};
    if (lean_ekf_update(&filter, sample->timestamp_ms, accel, gyro, &estimate)) {
        if (calibration_reinitializing) {
            calibration_reinitializing = false;
            mt07_stat_set(false);
            report_calibration(sample->timestamp_ms, BLE_CALIBRATION_READY);
        }
#ifdef CONFIG_MT07_DIAG_EKF_VERBOSE
        static uint32_t last_report_ms;
        if (sample->timestamp_ms - last_report_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
            last_report_ms = sample->timestamp_ms;
            ESP_LOGI(TAG, "Attitude roll=%.1f deg pitch=%.1f deg aiding=%u wheelies=%" PRIu32,
                     estimate.roll_rad / LEAN_DEG_TO_RAD, estimate.pitch_rad / LEAN_DEG_TO_RAD,
                     (unsigned)estimate.aiding, estimate.wheelie.wheelie_count);
        }
#endif
        output.roll_cdeg = (int16_t)lroundf(estimate.roll_rad * (100.0f / LEAN_DEG_TO_RAD));
        output.pitch_cdeg = (int16_t)lroundf(estimate.pitch_rad * (100.0f / LEAN_DEG_TO_RAD));
        output.aiding = (uint8_t)estimate.aiding;
    }
    ble_telemetry_submit_lean(&output);
    ble_telemetry_submit_imu(sample);
}

static bool gyro_retrim_requested(void) {
    return gyro_crt_requested;
}

/**
 * @brief Verify the BMI270 and run the IMU sampling task.
 * @param arg Unused task argument.
 */
static void run_imu(void *arg) {
    (void)arg;
    esp_err_t err = bmi270_test_connection();
    if (err == ESP_OK) {
        const esp_err_t load_err = gyro_trim_storage_load(&gyro_trim);
        gyro_trim_applied = load_err == ESP_OK;
        gyro_resume_state = gyro_trim_applied ? BLE_GYRO_RESTORED : BLE_GYRO_FACTORY;
        if (gyro_trim_applied) {
            ESP_LOGI(TAG, "Loaded gyro trim from ESP32 NVS (%u, %u, %u)",
                     gyro_trim.gain[0], gyro_trim.gain[1], gyro_trim.gain[2]);
        } else if (load_err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "Could not load gyro trim (%s)", esp_err_to_name(load_err));
            gyro_resume_state = BLE_GYRO_REJECTED;
        }
        for (;;) {
            gyro_report_pending = true;
            err = bmi270_stream_trimmed_samples(gyro_retrim_requested, on_imu,
                                                gyro_trim_applied ? &gyro_trim : NULL);
            if (err != ESP_OK) {
                if (!gyro_trim_applied) {
                    break;
                }
                ESP_LOGW(TAG, "Could not restore gyro trim. Restarting with factory settings");
                gyro_trim_applied = false;
                gyro_resume_state = BLE_GYRO_REJECTED;
                continue;
            }
            if (!gyro_crt_requested) {
                break;
            }
            gyro_crt_requested = false;
            lean_ekf_reset_attitude(&filter);
            bmi270_gyro_trim_t measured;
            esp_err_t trim_err = bmi270_calibrate_gyro(&measured);
            if (trim_err == ESP_OK) {
                trim_err = gyro_trim_storage_save(&measured);
            }
            if (trim_err == ESP_OK) {
                gyro_trim = measured;
                gyro_trim_applied = true;
                gyro_resume_state = BLE_GYRO_SAVED;
                ESP_LOGI(TAG, "Gyro CRT saved to ESP32 NVS (%u, %u, %u)",
                         gyro_trim.gain[0], gyro_trim.gain[1], gyro_trim.gain[2]);
            } else {
                gyro_resume_state = BLE_GYRO_REJECTED;
                ESP_LOGW(TAG, "Gyro CRT failed (%s). Retaining previous trim", esp_err_to_name(trim_err));
            }
        }
    }
    report_gyro(esp_log_timestamp(), BLE_GYRO_REJECTED);
    mt07_stat_set(false);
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
    ESP_ERROR_CHECK(mt07_func_init());
    ESP_ERROR_CHECK(mt07_stat_init());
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
    if (CONFIG_MT07_PIN_BATTERY_ADC >= 0 &&
        xTaskCreate(battery_voltage_run, "battery_adc", 3072, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not start the battery ADC task");
    }
    if (CONFIG_MT07_PIN_CAN_TX >= 0 && CONFIG_MT07_PIN_CAN_RX >= 0) {
        const esp_err_t err = engine_can_start();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Engine telemetry unavailable (%s)", esp_err_to_name(err));
        }
    }
}
