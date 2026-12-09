#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Raw motion sample using the configured ±8 g and ±1000 °/s ranges. */
typedef struct {
    uint32_t timestamp_ms; /**< Device uptime in milliseconds. */
    int16_t accel[3];      /**< Signed accelerometer counts in X, Y, Z order. */
    int16_t gyro[3];       /**< Signed gyroscope counts in X, Y, Z order. */
} bmi270_sample_t;
