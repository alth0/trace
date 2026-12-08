/**
 * @file lean_imu_frame.h
 * @brief Transform raw BMI270 samples for the lean EKF and its desktop replay.
 */
#pragma once

#include <math.h>
#include <stdint.h>

#include "bmi270_scale.h"

/** Radians per degree for the mounting angles and gyro conversion. */
#define LEAN_DEG_TO_RAD 0.0174532925199433f
/** Standard gravity in m/s². */
#define LEAN_GRAVITY_M_S2 9.80665f
/** BMI270 accelerometer conversion from raw counts to m/s². */
#define LEAN_BMI270_ACCEL_SCALE (BMI270_ACCEL_G_PER_COUNT * LEAN_GRAVITY_M_S2)
/** BMI270 gyroscope conversion from ±1000 °/s raw counts to rad/s. */
#define LEAN_BMI270_GYRO_SCALE (1000.0f * LEAN_DEG_TO_RAD / 32768.0f)

/**
 * @brief Derive tilt angles from a stationary specific-force vector.
 * @param[in] accel Specific force in X, Y, Z order, in any common units.
 * @param[out] roll Roll angle in radians.
 * @param[out] pitch Pitch angle in radians.
 */
static inline void lean_gravity_angles(const float accel[3], float *roll, float *pitch) {
    *roll = atan2f(-accel[1], -accel[2]);
    *pitch = atan2f(accel[0], hypotf(accel[1], accel[2]));
}

/**
 * @brief Build the sensor-to-motorcycle rotation from mounting angles.
 * @param[out] mount Rotation matrix from sensor to motorcycle coordinates.
 * @param[in] roll_deg X-axis rotation in degrees.
 * @param[in] pitch_deg Y-axis rotation in degrees.
 * @param[in] yaw_deg Z-axis rotation in degrees.
 */
static inline void lean_mount_rotation(float mount[3][3], float roll_deg,
                                       float pitch_deg, float yaw_deg) {
    const float roll = roll_deg * LEAN_DEG_TO_RAD;
    const float pitch = pitch_deg * LEAN_DEG_TO_RAD;
    const float yaw = yaw_deg * LEAN_DEG_TO_RAD;
    const float sr = sinf(roll), cr = cosf(roll);
    const float sp = sinf(pitch), cp = cosf(pitch);
    const float sy = sinf(yaw), cy = cosf(yaw);
    const float rotation[3][3] = {
        {cy * cp, cy * sp * sr - sy * cr, cy * sp * cr + sy * sr},
        {sy * cp, sy * sp * sr + cy * cr, sy * sp * cr - cy * sr},
        {-sp, cp * sr, cp * cr},
    };
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            mount[row][axis] = rotation[row][axis];
        }
    }
}

/**
 * @brief Convert raw BMI270 counts to physical units in motorcycle axes.
 * @param[in] mount Rotation matrix from sensor to motorcycle coordinates.
 * @param[in] raw_accel Accelerometer counts in sensor X, Y, Z order.
 * @param[in] raw_gyro Gyroscope counts in sensor X, Y, Z order.
 * @param[out] accel Motorcycle forward, right, and down specific force in m/s².
 * @param[out] gyro Motorcycle forward, right, and down angular rates in rad/s.
 */
static inline void lean_imu_to_body(const float mount[3][3], const int16_t raw_accel[3],
                                   const int16_t raw_gyro[3], float accel[3], float gyro[3]) {
    for (unsigned row = 0; row < 3; ++row) {
        accel[row] = 0.0f;
        gyro[row] = 0.0f;
        for (unsigned axis = 0; axis < 3; ++axis) {
            accel[row] += mount[row][axis] * raw_accel[axis] * LEAN_BMI270_ACCEL_SCALE;
            gyro[row] += mount[row][axis] * raw_gyro[axis] * LEAN_BMI270_GYRO_SCALE;
        }
    }
}
