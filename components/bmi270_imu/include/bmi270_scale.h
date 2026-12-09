/**
 * @file bmi270_scale.h
 * @brief Raw accelerometer units shared by the BMI270 driver and host tools.
 */
#pragma once

/** Full-scale accelerometer range selected by the shared BMI270 driver, in g. */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#define BMI270_ACCEL_RANGE_G CONFIG_MT07_IMU_ACCEL_RANGE_G
#define BMI270_GYRO_RANGE_DPS CONFIG_MT07_IMU_GYRO_RANGE_DPS
#else
/* Stock recording format for desktop replay and simulation. */
#define BMI270_ACCEL_RANGE_G 8
#define BMI270_GYRO_RANGE_DPS 1000
#endif
/** Convert signed 16-bit native accelerometer counts to g. */
#define BMI270_ACCEL_G_PER_COUNT (BMI270_ACCEL_RANGE_G / 32768.0f)

/** Gyroscope sensitivity in degrees per second per count. */
#define BMI270_GYRO_DPS_PER_COUNT (BMI270_GYRO_RANGE_DPS / 32768.0f)
