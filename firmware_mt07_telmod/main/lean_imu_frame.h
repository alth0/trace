/**
 * @file lean_imu_frame.h
 * @brief Transform raw BMI270 samples for the lean EKF and its desktop replay.
 */
#pragma once

#include <math.h>
#include <stdint.h>

/** Radians per degree for the mounting angles and gyro conversion. */
#define LEAN_DEG_TO_RAD 0.0174532925199433f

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
    const float accel_scale = 4.0f * 9.80665f / 32768.0f;
    const float gyro_scale = 1000.0f * LEAN_DEG_TO_RAD / 32768.0f;
    for (unsigned row = 0; row < 3; ++row) {
        accel[row] = 0.0f;
        gyro[row] = 0.0f;
        for (unsigned axis = 0; axis < 3; ++axis) {
            accel[row] += mount[row][axis] * raw_accel[axis] * accel_scale;
            gyro[row] += mount[row][axis] * raw_gyro[axis] * gyro_scale;
        }
    }
}
