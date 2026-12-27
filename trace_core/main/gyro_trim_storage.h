#pragma once

#include "bmi270_imu.h"

/** One atomic record tying FOC offsets to the CRT performed before them. */
typedef struct {
    bmi270_gyro_trim_t gyro;
    bmi270_foc_trim_t foc;
    uint8_t foc_valid;
} imu_calibration_record_t;

/** Load the combined record or migrate a previously saved CRT-only record. */
esp_err_t imu_calibration_storage_load(imu_calibration_record_t *record);

/** Commit CRT and optional FOC to ESP32 NVS in one blob. */
esp_err_t imu_calibration_storage_save(const imu_calibration_record_t *record);
