/**
 * @file bmi270_scale.h
 * @brief Raw accelerometer units shared by the BMI270 driver and host tools.
 */
#pragma once

/** Full-scale accelerometer range selected by the shared BMI270 driver, in g. */
#define BMI270_ACCEL_RANGE_G 8
/** Convert signed 16-bit native accelerometer counts to g. */
#define BMI270_ACCEL_G_PER_COUNT (BMI270_ACCEL_RANGE_G / 32768.0f)
