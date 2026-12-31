/**
 * @file lean_ekf.h
 * @brief Input, estimate, and state for the motorcycle lean EKF.
 */
#pragma once

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
#include "vehicle_velocity.h"
#endif
#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Correction used for a valid estimate.
 */
typedef enum {
    LEAN_GYRO_ONLY = 1,
    LEAN_GRAVITY_AIDED = 2,
    LEAN_GPS_AIDED = 3,
} lean_aiding_t;

/** Wheelie estimate and active or latest event metrics. */
typedef struct {
    bool wheelie_active;
    uint32_t wheelie_count; /**< Completed events meeting the configured minimum duration. */
    float wheelie_current_pitch_deg; /**< Pitch relative to the learned road baseline. */
    float wheelie_peak_pitch_deg;
    uint32_t wheelie_duration_ms;
    float wheelie_distance_m;
} lean_wheelie_t;

/**
 * @brief Attitude estimate for one IMU sample.
 */
typedef struct {
    uint32_t timestamp_ms; /**< IMU sample time in device uptime milliseconds. */
    float roll_rad; /**< Roll in radians. Positive is right lean. */
    float pitch_rad; /**< Pitch in radians. Positive is nose up. */
    lean_aiding_t aiding; /**< Latest eligible correction mode. */
    lean_wheelie_t wheelie;
} lean_estimate_t;

/**
 * @brief Filter state and most recent GPS velocity pair. Zero-initialize before use.
 */
typedef struct {
    float state[4]; /**< Roll, pitch, and X/Y gyro biases. */
    float covariance[4][4]; /**< State covariance in the same order as state. */
    float previous_accel[3]; /**< Last eligible measurement before two-sample averaging. */
    float accel_average[3]; /**< Smoothed body specific force for use under vibration, in m/s². */
    float longitudinal_residual_m_s2; /**< Filtered disagreement along the accelerometer X axis. */
    uint32_t correction_phase_ms; /**< Elapsed time modulo the 10 ms correction period. */
    lean_aiding_t correction_aiding; /**< Latest correction mode between measurement updates. */
    uint32_t imu_ms; /**< Previous IMU timestamp in device uptime milliseconds. */
    uint32_t quiet_ms; /**< Accumulated quiet time before initialization. */
    uint32_t quiet_samples; /**< Number of samples in the current stationary mean. */
    float gyro_z_bias_rad_s; /**< Body Z quiet-window mean, fixed after initialization. */
    uint32_t gravity_quiet_since_ms; /**< First sample of the current GPS-less quiet window. */
    uint32_t dynamic_hold_until_ms; /**< Uptime deadline for suppressing GPS aiding. */
    uint32_t gps_recovery_elapsed_ms; /**< Time spent in the current GPS variance ramp, capped at its duration. */
    uint32_t gps_recovery_duration_ms; /**< Duration of the selected hold or outage recovery ramp. */
    bool initialized; /**< True if attitude and biases are initialized. */
    bool previous_accel_valid; /**< Previous IMU update passed the accelerometer gates. */
    bool accel_average_valid; /**< True after the accelerometer average has been seeded. */
    bool gravity_quiet_tracking; /**< True while all GPS-less gravity checks pass. */
    bool dynamic_hold_active; /**< True when a hold deadline is pending, including at rollover. */
    bool gps_recovery_after_hold; /**< Use the hold recovery profile. */
    bool gps_aiding_active; /**< True if GPS aiding was eligible at the last IMU update and has stayed usable. */

    uint32_t gps_ms; /**< Latest accepted GPS receive time in device uptime milliseconds. */
    uint32_t gps_epoch_ms; /**< Latest accepted GPS time of week in milliseconds. */
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
    vehicle_velocity_t velocity;
    float pending_speed[VV_SOURCES];
    unsigned pending_mask;
    float speed_m_s, forward_m_s2;
#else
    float north_m_s; /**< Latest north velocity in m/s. */
    float east_m_s; /**< Latest east velocity in m/s. */
    float speed_m_s; /**< Latest horizontal speed in m/s. */
    float north_accel_m_s2; /**< Unsmoothed north acceleration from the last accepted velocity pair in m/s². */
    float east_accel_m_s2; /**< Unsmoothed east acceleration from the last accepted velocity pair in m/s². */
    float forward_m_s2; /**< Forward acceleration from speed slope or startup derivative. */
    struct {
        uint32_t epoch_ms;
        float speed_m_s;
    } speed_history[8]; /**< Accepted GNSS fixes in chronological order. */
    unsigned speed_count;
#endif
    bool gps_valid; /**< True after a receiver fix passes validation. */
    bool gps_moving; /**< Last accepted velocity indicated movement. */
    bool acceleration_valid; /**< True if the GPS velocity pair yielded usable acceleration. */

    lean_wheelie_t wheelie;
    struct {
        float peak_pitch_deg;
        uint32_t duration_ms;
        float distance_m;
    } last_wheelie; /**< Last counted event, retained if a short lift is rejected. */
    float road_pitch_baseline_deg;
    uint32_t wheelie_lift_ms; /**< Latest qualifying nose-up rate timestamp. */
    uint32_t wheelie_exit_ms; /**< Consecutive milliseconds below the hold conditions. */
    bool wheelie_lift_recent; /**< True after a lift cue that can still qualify for entry. */
} lean_ekf_t;

/**
 * @brief Require a fresh quiet interval and discard any pending dynamic hold.
 * @param[in,out] filter Filter to reinitialize on later IMU samples with its cached GPS inputs.
 */
void lean_ekf_reset_attitude(lean_ekf_t *filter);

/**
 * @brief Update the cached GPS velocity and derive forward acceleration.
 * @param[in,out] filter Zero-initialized filter instance.
 * @param[in] timestamp_ms Device uptime when the GPS packet was received.
 * @param[in] epoch_ms Receiver time of week in milliseconds.
 * @param[in] north_m_s North velocity in m/s.
 * @param[in] east_m_s East velocity in m/s.
 * @param[in] valid Whether the receiver fix and speed accuracy passed validation.
 */
void lean_ekf_gps(lean_ekf_t *filter, uint32_t timestamp_ms, uint32_t epoch_ms,
                  float north_m_s, float east_m_s, bool valid);

/**
 * @brief Process one IMU sample in motorcycle forward, right, down axes.
 * @param[in,out] filter Zero-initialized filter instance.
 * @param[in] timestamp_ms IMU sample timestamp in device uptime milliseconds.
 * @param[in] accel Accelerometer specific force in m/s².
 * @param[in] gyro Gyro angular rates in rad/s.
 * @param[out] estimate Output written when a valid estimate is available.
 * @return True if the estimate was written.
 */
bool lean_ekf_update(lean_ekf_t *filter, uint32_t timestamp_ms, const float accel[3],
                     const float gyro[3], lean_estimate_t *estimate);

#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
/** Stage a fresh wheel observation for the next IMU step. */
void lean_ekf_wheel(lean_ekf_t *filter, velocity_source_t source, float speed_m_s);
#endif
