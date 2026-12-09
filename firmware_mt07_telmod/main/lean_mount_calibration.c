/**
 * @file lean_mount_calibration.c
 * @brief Validate stationary BMI270 samples and calculate mounting tilt.
 */
#include "lean_mount_calibration.h"
#include "lean_config.h"
#include "lean_imu_frame.h"

/** Time for the bike to settle after releasing FUNC. */
#define SETTLE_MS CONFIG_MT07_IMU_TARE_SETTLE_MS
/** Required span of stationary IMU data. */
#define CALIBRATION_MS CONFIG_MT07_IMU_TARE_DURATION_MS
/** Largest allowed gap between accepted samples. */
#define MAX_SAMPLE_GAP_MS CONFIG_MT07_IMU_TARE_MAX_GAP_MS
/** Quiet acceleration magnitude tolerance in m/s². */
#define ACCEL_NORM_TOLERANCE (CONFIG_MT07_IMU_TARE_ACCEL_BAND_MM_S2 * 0.001f)
/** Quiet gyro magnitude limit in rad/s. */
#define GYRO_NORM_LIMIT (CONFIG_MT07_IMU_TARE_MAX_GYRO_MRAD_S * 0.001f)
/** Maximum specific-force deviation from the first accepted sample in m/s². */
#define ACCEL_STABILITY_LIMIT (CONFIG_MT07_IMU_TARE_MAX_ACCEL_CHANGE_MM_S2 * 0.001f)

/**
 * @brief Compute the length of a sensor vector.
 * @param vector Sensor vector in X, Y, Z order.
 * @return Euclidean magnitude.
 */
static float magnitude(const float vector[3]) {
    return sqrtf(vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2]);
}

void lean_mount_calibration_start(lean_mount_calibration_t *calibration, uint32_t timestamp_ms) {
    *calibration = (lean_mount_calibration_t){.active = true, .requested_ms = timestamp_ms};
}

lean_mount_result_t lean_mount_calibration_sample(
    lean_mount_calibration_t *calibration, uint32_t timestamp_ms,
    const int16_t raw_accel[3], const int16_t raw_gyro[3], bool gps_moving, float offsets_deg[2]) {
    if (!calibration->active || timestamp_ms - calibration->requested_ms < SETTLE_MS) {
        return LEAN_MOUNT_WAITING;
    }

    const bool first = calibration->samples == 0;
    const uint32_t gap = timestamp_ms - calibration->previous_ms;
    if (!first && gap == 0) {
        return LEAN_MOUNT_WAITING;
    }

    float accel[3], gyro[3], deviation[3];
    for (unsigned axis = 0; axis < 3; ++axis) {
        accel[axis] = raw_accel[axis] * LEAN_BMI270_ACCEL_SCALE;
        gyro[axis] = raw_gyro[axis] * LEAN_BMI270_GYRO_SCALE;
        deviation[axis] = accel[axis] - calibration->reference[axis];
    }
    if (gps_moving || fabsf(magnitude(accel) - LEAN_GRAVITY_M_S2) >= ACCEL_NORM_TOLERANCE ||
        magnitude(gyro) >= GYRO_NORM_LIMIT ||
        (!first && (gap > MAX_SAMPLE_GAP_MS || magnitude(deviation) >= ACCEL_STABILITY_LIMIT))) {
        calibration->active = false;
        return LEAN_MOUNT_REJECTED;
    }

    if (first) {
        calibration->first_ms = timestamp_ms;
        for (unsigned axis = 0; axis < 3; ++axis) {
            calibration->reference[axis] = accel[axis];
        }
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        calibration->sum[axis] += accel[axis];
    }
    calibration->previous_ms = timestamp_ms;
    ++calibration->samples;
    if (timestamp_ms - calibration->first_ms < CALIBRATION_MS) {
        return LEAN_MOUNT_WAITING;
    }

    const float count = (float)calibration->samples;
    const float mean[3] = {calibration->sum[0] / count, calibration->sum[1] / count,
                           calibration->sum[2] / count};
    float roll, pitch;
    lean_gravity_angles(mean, &roll, &pitch);
    offsets_deg[0] = roll / LEAN_DEG_TO_RAD;
    offsets_deg[1] = pitch / LEAN_DEG_TO_RAD;
    calibration->active = false;
    return LEAN_MOUNT_READY;
}
