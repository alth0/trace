#pragma once

#include "bmi270_imu.h"

/** Load the sensitivity trim saved in ESP32 NVS. */
esp_err_t gyro_trim_storage_load(bmi270_gyro_trim_t *trim);

/** Commit changed sensitivity trim registers to ESP32 NVS. */
esp_err_t gyro_trim_storage_save(const bmi270_gyro_trim_t *trim);
