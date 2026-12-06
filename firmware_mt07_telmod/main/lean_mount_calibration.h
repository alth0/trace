/**
 * @file lean_mount_calibration.h
 * @brief Derive roll and pitch mounting offsets from a quiet IMU sample window.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Result of processing an IMU sample for mounting calibration. */
typedef enum {
    LEAN_MOUNT_WAITING,  /**< No result yet or no calibration in progress. */
    LEAN_MOUNT_READY,    /**< Two mounting angles are available. */
    LEAN_MOUNT_REJECTED, /**< Movement or a sample gap invalidated the window. */
} lean_mount_result_t;

/** State of one requested calibration. Zero-initialize before use. */
typedef struct {
    bool active;            /**< A calibration request is pending. */
    uint32_t requested_ms;  /**< IMU clock time when calibration was requested. */
    uint32_t first_ms;      /**< Timestamp of the first accepted sample. */
    uint32_t previous_ms;   /**< Timestamp of the most recent accepted sample. */
    unsigned samples;       /**< Number of accepted samples used in the average. */
    float reference[3];     /**< Initial specific force in sensor axes in m/s². */
    float sum[3];           /**< Accumulated specific force in sensor axes in m/s². */
} lean_mount_calibration_t;

/**
 * @brief Start a new calibration after a short settling interval.
 * @param[out] calibration Calibration state to reset.
 * @param[in] timestamp_ms Current IMU timestamp in device uptime milliseconds.
 */
void lean_mount_calibration_start(lean_mount_calibration_t *calibration, uint32_t timestamp_ms);

/**
 * @brief Average two seconds of stationary IMU data to estimate mounting tilt.
 * @param[in,out] calibration Active calibration state.
 * @param[in] timestamp_ms IMU timestamp in device uptime milliseconds.
 * @param[in] raw_accel Accelerometer counts in sensor X, Y, Z order.
 * @param[in] raw_gyro Gyroscope counts in sensor X, Y, Z order.
 * @param[in] gps_moving Whether the GPS input indicates motion.
 * @param[out] offsets_deg Roll and pitch offsets in degrees written on success.
 * @return Progress or result of the calibration window.
 */
lean_mount_result_t lean_mount_calibration_sample(
    lean_mount_calibration_t *calibration, uint32_t timestamp_ms,
    const int16_t raw_accel[3], const int16_t raw_gyro[3], bool gps_moving, float offsets_deg[2]);
