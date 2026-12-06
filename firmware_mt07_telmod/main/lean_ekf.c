/**
 * @file lean_ekf.c
 * @brief Motorcycle roll and pitch estimation with GPS-aided accelerometer correction.
 * @see @ref md_lean__ekf
 */
#include "lean_ekf.h"

#include <math.h>
#include <string.h>

/**
 * @brief Standard gravitational acceleration in meters per second squared.
 */
#define GRAVITY_M_S2 9.80665f
/**
 * @brief Half a revolution in radians.
 */
#define PI_RAD 3.14159265359f
/**
 * @brief Largest accepted absolute pitch for the Euler-angle filter.
 */
#define MAX_PITCH_RAD (75.0f * PI_RAD / 180.0f)
/**
 * @brief Maximum age of a GPS velocity update eligible for aiding.
 */
#define GPS_MAX_AGE_MS 500
/**
 * @brief GPS week length in milliseconds for navigation epoch rollover.
 */
#define GPS_WEEK_MS 604800000UL
/** @brief Absolute Euler roll rate above which GPS aiding is suspended, in rad/s. */
#define DYNAMIC_ROLL_RATE_RAD_S 0.14f
/** @brief Time to wait after a rapid roll for the GPS acceleration to catch up. */
#define DYNAMIC_HOLD_MS 650u

/**
 * @brief Indices of the four filter states.
 */
enum { ROLL, PITCH, BIAS_X, BIAS_Y, STATE_COUNT };

/**
 * @brief Compute the length of a three-axis sensor vector.
 * @param v Vector components in X, Y, Z order.
 * @return Euclidean magnitude.
 */
static float norm3(const float v[3]) {
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/**
 * @brief Check whether the last accepted GPS velocity is fresh.
 * @param filter Filter state.
 * @param now_ms Current device uptime in milliseconds.
 * @return True if a valid velocity was received within the age limit.
 */
static bool recent_gps(const lean_ekf_t *filter, uint32_t now_ms) {
    return filter->gps_valid && now_ms - filter->gps_ms <= GPS_MAX_AGE_MS;
}

void lean_ekf_gps(lean_ekf_t *filter, uint32_t timestamp_ms, uint32_t epoch_ms,
                  float north_m_s, float east_m_s, bool valid) {
    if (!valid) {
        filter->gps_valid = false;
        filter->acceleration_valid = false;
        return;
    }
    if (filter->gps_valid && epoch_ms == filter->gps_epoch_ms) {
        return;
    }
    const uint32_t dt_ms = epoch_ms >= filter->gps_epoch_ms ?
        epoch_ms - filter->gps_epoch_ms : GPS_WEEK_MS - filter->gps_epoch_ms + epoch_ms;
    const bool consecutive = recent_gps(filter, timestamp_ms) && dt_ms >= 50 && dt_ms <= 400;
    const float speed = hypotf(north_m_s, east_m_s);
    const float mid_north = 0.5f * (north_m_s + filter->north_m_s);
    const float mid_east = 0.5f * (east_m_s + filter->east_m_s);
    const float mid_speed = hypotf(mid_north, mid_east);
    if (consecutive && speed >= 2.5f && filter->speed_m_s >= 2.5f && mid_speed >= 2.5f) {
        const float dt = dt_ms * 0.001f;
        const float a_north = (north_m_s - filter->north_m_s) / dt;
        const float a_east = (east_m_s - filter->east_m_s) / dt;
        if (hypotf(a_north, a_east) <= 18.0f) {
            // Rotate the velocity derivative into the direction of travel.
            const float forward = (a_north * mid_north + a_east * mid_east) / mid_speed;
            const float right = (a_east * mid_north - a_north * mid_east) / mid_speed;
            const float gain = filter->acceleration_valid ? dt / (0.15f + dt) : 1.0f;
            filter->forward_m_s2 += gain * (forward - filter->forward_m_s2);
            filter->right_m_s2 += gain * (right - filter->right_m_s2);
            filter->acceleration_valid = true;
        } else {
            filter->acceleration_valid = false;
        }
    } else {
        filter->acceleration_valid = false;
    }
    filter->gps_ms = timestamp_ms;
    filter->gps_epoch_ms = epoch_ms;
    filter->north_m_s = north_m_s;
    filter->east_m_s = east_m_s;
    filter->speed_m_s = speed;
    filter->gps_valid = true;
    filter->gps_moving = speed >= 0.6f;
}

/**
 * @brief Propagate attitude and covariance with the gyro rates and process noise.
 * @param[in,out] filter Filter state and covariance.
 * @param[in] gyro Body angular rates in radians per second.
 * @param[in] dt Time since the last IMU sample in seconds.
 * @return Bias-corrected Euler roll rate in radians per second.
 */
static float predict(lean_ekf_t *filter, const float gyro[3], float dt) {
    float *state = filter->state;
    const float sr = sinf(state[ROLL]);
    const float cr = cosf(state[ROLL]);
    const float tangent = tanf(state[PITCH]);
    const float q = gyro[1] - state[BIAS_Y];
    const float yaw_term = sr * q + cr * gyro[2];
    const float roll_rate = gyro[0] - state[BIAS_X] + tangent * yaw_term;
    const float pitch_rate = cr * q - sr * gyro[2];

    // Jacobian of the roll and pitch Euler-rate equations.
    const float f[STATE_COUNT][STATE_COUNT] = {
        {1.0f + dt * tangent * pitch_rate, dt * yaw_term * (1.0f + tangent * tangent),
         -dt, -dt * sr * tangent},
        {-dt * yaw_term, 1.0f, 0.0f, -dt * cr},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    state[ROLL] = remainderf(state[ROLL] + dt * roll_rate, 2.0f * PI_RAD);
    state[PITCH] += dt * pitch_rate;

    const float noise[STATE_COUNT] = {0.0012f, 0.0012f, 0.00002f, 0.00002f};
    float fp[STATE_COUNT][STATE_COUNT] = {0};
    for (unsigned i = 0; i < STATE_COUNT; ++i) {
        for (unsigned j = 0; j < STATE_COUNT; ++j) {
            for (unsigned k = 0; k < STATE_COUNT; ++k) {
                fp[i][j] += f[i][k] * filter->covariance[k][j];
            }
        }
    }
    for (unsigned i = 0; i < STATE_COUNT; ++i) {
        for (unsigned j = i; j < STATE_COUNT; ++j) {
            float value = i == j ? noise[i] * dt : 0.0f;
            for (unsigned k = 0; k < STATE_COUNT; ++k) {
                value += fp[i][k] * f[j][k];
            }
            filter->covariance[i][j] = value;
            filter->covariance[j][i] = value;
        }
    }
    return roll_rate;
}

/**
 * @brief Apply a scalar EKF correction for one accelerometer axis.
 * @param[in,out] filter Filter state and covariance.
 * @param[in] measured Specific force measured along this body axis in m/s².
 * @param[in] axis Body axis index in X, Y, Z order.
 * @param[in] forward Estimated forward acceleration in m/s².
 * @param[in] right Estimated rightward acceleration in m/s².
 * @param[in] variance Specific force measurement variance in (m/s²)².
 */
static void correct_axis(lean_ekf_t *filter, float measured, unsigned axis,
                         float forward, float right, float variance) {
    const float sr = sinf(filter->state[ROLL]);
    const float cr = cosf(filter->state[ROLL]);
    const float sp = sinf(filter->state[PITCH]);
    const float cp = cosf(filter->state[PITCH]);

    // Rotate the horizontal GPS acceleration and gravity into the body frame.
    const float x = cp * forward + sp * GRAVITY_M_S2;
    const float z_before_roll = sp * forward - cp * GRAVITY_M_S2;
    const float y = cr * right + sr * z_before_roll;
    const float z = -sr * right + cr * z_before_roll;
    const float expected[3] = {x, y, z};
    const float h[3][STATE_COUNT] = {
        {0.0f, -z_before_roll, 0.0f, 0.0f},
        {z, sr * x, 0.0f, 0.0f},
        {-y, cr * x, 0.0f, 0.0f},
    };

    float ph[STATE_COUNT] = {0};
    float innovation_variance = variance;
    for (unsigned i = 0; i < STATE_COUNT; ++i) {
        for (unsigned j = 0; j < STATE_COUNT; ++j) {
            ph[i] += filter->covariance[i][j] * h[axis][j];
        }
        innovation_variance += h[axis][i] * ph[i];
    }
    const float innovation = measured - expected[axis];
    for (unsigned i = 0; i < STATE_COUNT; ++i) {
        const float gain = ph[i] / innovation_variance;
        filter->state[i] += gain * innovation;
        for (unsigned j = i; j < STATE_COUNT; ++j) {
            const float value = filter->covariance[i][j] - gain * ph[j];
            filter->covariance[i][j] = value;
            filter->covariance[j][i] = value;
        }
    }
}

/**
 * @brief Seed attitude, gyro biases, and covariance after a quiet interval.
 * @param[in,out] filter Filter state and quiet-time accumulator.
 * @param[in] accel Body specific force in m/s².
 * @param[in] gyro Body angular rates in radians per second.
 * @param[in] quiet True when this IMU sample meets the quiet conditions.
 * @param[in] dt_ms Time since the last IMU sample in milliseconds.
 * @return True if initialization completed.
 */
static bool initialize(lean_ekf_t *filter, const float accel[3], const float gyro[3],
                       bool quiet, uint32_t dt_ms) {
    filter->quiet_ms = quiet ? filter->quiet_ms + dt_ms : 0;
    if (filter->quiet_ms < 500) {
        return false;
    }

    filter->state[ROLL] = atan2f(-accel[1], -accel[2]);
    filter->state[PITCH] = atan2f(accel[0], hypotf(accel[1], accel[2]));
    if (fabsf(filter->state[PITCH]) > MAX_PITCH_RAD) {
        filter->quiet_ms = 0;
        return false;
    }
    filter->state[BIAS_X] = gyro[0];
    filter->state[BIAS_Y] = gyro[1];
    memset(filter->covariance, 0, sizeof(filter->covariance));
    filter->covariance[ROLL][ROLL] = 0.04f;
    filter->covariance[PITCH][PITCH] = 0.04f;
    filter->covariance[BIAS_X][BIAS_X] = 0.0025f;
    filter->covariance[BIAS_Y][BIAS_Y] = 0.0025f;
    filter->initialized = true;
    return true;
}

/**
 * @brief Require a fresh quiet interval and discard any pending dynamic hold.
 * @param[in,out] filter Filter to reinitialize on later IMU samples.
 */
static void reset_attitude(lean_ekf_t *filter) {
    filter->initialized = false;
    filter->quiet_ms = 0;
    filter->dynamic_hold_until_ms = 0;
    filter->dynamic_hold_active = false;
}

bool lean_ekf_update(lean_ekf_t *filter, uint32_t timestamp_ms, const float accel[3],
                     const float gyro[3], lean_estimate_t *estimate) {
    uint32_t dt_ms = timestamp_ms - filter->imu_ms;
    filter->imu_ms = timestamp_ms;
    if (dt_ms > 100) {
        reset_attitude(filter);
        dt_ms = 0;
    }

    const float accel_norm = norm3(accel);
    const bool gps_recent = recent_gps(filter, timestamp_ms);
    const bool quiet = !filter->gps_moving &&
                       fabsf(accel_norm - GRAVITY_M_S2) < 0.5f && norm3(gyro) < 0.08f;
    lean_aiding_t aiding = LEAN_GYRO_ONLY;
    if (!filter->initialized) {
        if (!initialize(filter, accel, gyro, quiet, dt_ms)) {
            return false;
        }
        aiding = LEAN_GRAVITY_AIDED;
    } else if (dt_ms != 0) {
        const float roll_rate = predict(filter, gyro, dt_ms * 0.001f);
        if (fabsf(roll_rate) > DYNAMIC_ROLL_RATE_RAD_S) {
            filter->dynamic_hold_until_ms = timestamp_ms + DYNAMIC_HOLD_MS;
            filter->dynamic_hold_active = true;
        }
        filter->dynamic_hold_active = filter->dynamic_hold_active &&
            (int32_t)(filter->dynamic_hold_until_ms - timestamp_ms) > 0;

        // After a rapid roll, the differentiated and smoothed GPS velocity can still
        // describe the previous turn. Keep a quiet gravity correction available.
        const bool gps_aided = !filter->dynamic_hold_active && gps_recent &&
                               filter->acceleration_valid;
        const float forward = gps_aided ? filter->forward_m_s2 : 0.0f;
        const float right = gps_aided ? filter->right_m_s2 : 0.0f;
        const float expected_norm = sqrtf(forward * forward + right * right +
                                          GRAVITY_M_S2 * GRAVITY_M_S2);
        // Reject bumps or acceleration that the horizontal GPS model cannot explain.
        if (quiet || (gps_aided && fabsf(accel_norm - expected_norm) < 2.5f)) {
            const float measurement_variance = gps_aided ? 4.0f : 0.36f;
            for (unsigned axis = 0; axis < 3; ++axis) {
                correct_axis(filter, accel[axis], axis, forward, right, measurement_variance);
            }
            aiding = gps_aided ? LEAN_GPS_AIDED : LEAN_GRAVITY_AIDED;
        }
    }

    if (!isfinite(filter->state[ROLL]) || !isfinite(filter->state[PITCH]) ||
        fabsf(filter->state[PITCH]) > MAX_PITCH_RAD) {
        reset_attitude(filter);
        return false;
    }

    *estimate = (lean_estimate_t) {
        .timestamp_ms = timestamp_ms,
        .roll_rad = remainderf(filter->state[ROLL], 2.0f * PI_RAD),
        .pitch_rad = filter->state[PITCH],
        .aiding = aiding,
    };
    return true;
}
