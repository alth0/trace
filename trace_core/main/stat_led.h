#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    STAT_IDLE, STAT_CALIBRATING, STAT_SUSPENDED, STAT_SUCCESS, STAT_REJECTED
} stat_calibration_t;

esp_err_t stat_led_start(int core);
void stat_imu_sample(uint32_t timestamp_ms, bool ready);
void stat_imu_failed(void);
void stat_gps_sample(bool valid);
void stat_ble_failed(void);
void stat_calibration(stat_calibration_t state);
bool stat_take_tare(void);
