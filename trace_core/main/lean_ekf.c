/**
 * @file lean_ekf.c
 * @brief Motorcycle roll and pitch estimation with GPS and gyro-aided acceleration correction.
 * @see @ref md_lean__ekf
 */
#include "lean_ekf.h"
#include "sdkconfig.h"
#include "lean_imu_frame.h"

#include <math.h>
#include <string.h>

/**
 * @brief Standard gravitational acceleration in meters per second squared.
 */
#define GRAVITY_M_S2 9.80665f
#define CORRECTION_PERIOD_MS 10u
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
#define GPS_MAX_AGE_MS CONFIG_MT07_GPS_DROPOUT_TIMEOUT_MS
/**
 * @brief GPS week length in milliseconds for navigation epoch rollover.
 */
#define GPS_WEEK_MS 604800000UL
/** @brief Minimum ground speed for using GPS velocity differences, in m/s. */
#define GPS_AID_MIN_SPEED_M_S (CONFIG_MT07_EKF_GPS_MIN_SPEED_MM_S * 0.001f)
/** @brief Base tolerance for GPS velocity prediction error in m/s. */
#define GPS_VELOCITY_TOLERANCE_M_S (CONFIG_MT07_EKF_GPS_VELOCITY_TOLERANCE_MM_S * 0.001f)
/** @brief Jerk allowance used to grow GPS velocity tolerance with elapsed time, in m/s³. */
#define GPS_JERK_ALLOWANCE_M_S3 CONFIG_MT07_EKF_GPS_JERK_ALLOWANCE_M_S3
/** @brief Absolute Euler roll rate above which GPS aiding is suspended, in rad/s. */
#define DYNAMIC_ROLL_RATE_RAD_S (CONFIG_MT07_EKF_DYNAMIC_ROLL_RATE_MRAD_S * 0.001f)
/** @brief Time to wait after a rapid roll for the GPS acceleration to catch up. */
#define DYNAMIC_HOLD_MS CONFIG_MT07_EKF_DYNAMIC_HOLD_MS
/** @brief Recovery time when a roll hold ends with usable GPS throughout. */
#define GPS_HOLD_RECOVERY_MS CONFIG_MT07_EKF_HOLD_RAMP_MS
/** @brief Initial GPS measurement variance multiplier following a roll hold. */
#define GPS_HOLD_RECOVERY_R_SCALE CONFIG_MT07_EKF_HOLD_R_MULTIPLIER
/** @brief Recovery time after missing or unusable GPS acceleration. */
#define GPS_OUTAGE_RECOVERY_MS CONFIG_MT07_EKF_OUTAGE_RAMP_MS
/** @brief Initial GPS measurement variance multiplier following an outage. */
#define GPS_OUTAGE_RECOVERY_R_SCALE CONFIG_MT07_EKF_OUTAGE_R_MULTIPLIER
/** @brief Required uninterrupted GPS-less quiet interval before gravity can aid. */
#define GRAVITY_QUIET_MS CONFIG_MT07_EKF_GRAVITY_FALLBACK_QUIET_MS
/** @brief Maximum deviation of the raw acceleration magnitude from gravity. */
#define GRAVITY_QUIET_BAND_M_S2 (CONFIG_MT07_EKF_GRAVITY_FALLBACK_MAX_ACCEL_DIFF_MM_S2 * 0.001f)
/** @brief Minimum GPS-less gravity measurement variance, in (m/s²)². */
#define GRAVITY_FALLBACK_VARIANCE (CONFIG_MT07_EKF_R_GRAVITY_TEN_THOUSANDTHS * 0.0001f)
/** @brief Minimum correction time constant when the predicted uncertainty grows. */
#define GRAVITY_CORRECTION_MS (float)CONFIG_MT07_EKF_GRAVITY_CORRECTION_MS
/** @brief Time constant of the accelerometer average used during vibration. */
#define ACCEL_AVERAGE_MS (float)CONFIG_MT07_EKF_ACCEL_AVERAGE_MS
/** @brief Sample-to-average residual where accelerometer smoothing begins, in m/s². */
#define ACCEL_SMOOTHING_START_M_S2 (CONFIG_MT07_EKF_ACCEL_SMOOTHING_START_MM_S2 * 0.001f)
/** @brief Sample-to-average residual where the correction uses the full average, in m/s². */
#define ACCEL_SMOOTHING_WIDTH_M_S2 (CONFIG_MT07_EKF_ACCEL_SMOOTHING_WIDTH_MM_S2 * 0.001f)
/** @brief Raw magnitude error above which an impulse is excluded from the average, in m/s². */
#define ACCEL_IMPULSE_ERROR_M_S2 (CONFIG_MT07_EKF_ACCEL_IMPULSE_ERROR_MM_S2 * 0.001f)
/** @brief Time constant of the signed longitudinal force mismatch, in ms. */
#define PITCH_RESIDUAL_AVERAGE_MS (float)CONFIG_MT07_EKF_PITCH_RESIDUAL_AVERAGE_MS
/** @brief Longitudinal mismatch below which pitch uses its base variance. */
#define PITCH_RESIDUAL_START_M_S2 (CONFIG_MT07_EKF_PITCH_RESIDUAL_START_MM_S2 * 0.001f)
/** @brief Longitudinal mismatch at which pitch uses its maximum variance. */
#define PITCH_RESIDUAL_WIDTH_M_S2 (CONFIG_MT07_EKF_PITCH_RESIDUAL_WIDTH_MM_S2 * 0.001f)
/** @brief Maximum variance multiplier for the pitch-sensitive body X measurement. */
#define PITCH_MAX_R_SCALE CONFIG_MT07_EKF_PITCH_MAX_R_MULTIPLIER

#define ROAD_PITCH_AVERAGE_MS (float)CONFIG_MT07_WHEELIE_GRADE_FILTER_MS
#define WHEELIE_LIFT_WINDOW_MS CONFIG_MT07_WHEELIE_LIFT_WINDOW_MS
#define WHEELIE_EXIT_DEBOUNCE_MS CONFIG_MT07_WHEELIE_EXIT_DEBOUNCE_MS
#define WHEELIE_MIN_DURATION_MS CONFIG_MT07_WHEELIE_MIN_DURATION_MS
#define WHEELIE_R_SCALE CONFIG_MT07_WHEELIE_R_MULTIPLIER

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
 * @brief Blend an accepted accelerometer sample toward its average under vibration.
 * @param[in,out] filter Filter state.
 * @param[in] accel Instantaneous body specific force, after the impulse check.
 * @param dt_ms Time since the previous IMU sample in milliseconds.
 * @param[out] measured Specific force to use for correction.
 */
static void accel_for_correction(lean_ekf_t *filter, const float accel[3], uint32_t dt_ms,
                                 float measured[3]) {
    if (!filter->accel_average_valid) {
        memcpy(filter->accel_average, accel, sizeof(filter->accel_average));
        filter->accel_average_valid = true;
    }
    const float weight = dt_ms / (ACCEL_AVERAGE_MS + dt_ms);
    float residual[3];
    for (unsigned axis = 0; axis < 3; ++axis) {
        filter->accel_average[axis] += weight * (accel[axis] - filter->accel_average[axis]);
        residual[axis] = accel[axis] - filter->accel_average[axis];
    }
    const float fraction = (norm3(residual) - ACCEL_SMOOTHING_START_M_S2) /
                           (ACCEL_SMOOTHING_WIDTH_M_S2);
    const float blend = fminf(1.0f, fmaxf(0.0f, fraction));
    for (unsigned axis = 0; axis < 3; ++axis) {
        measured[axis] = accel[axis] - blend * residual[axis];
    }
}

/**
 * @brief Downweight the pitch measurement while GPS acceleration trails the IMU.
 * @param[in,out] filter Predicted attitude and filtered longitudinal residual.
 * @param accel_x Raw longitudinal specific force, in m/s².
 * @param forward GPS-derived forward acceleration, or zero for gravity aiding.
 * @param dt_ms Time since the previous IMU sample, in milliseconds.
 * @return Variance multiplier for the body X correction.
 */
static float pitch_variance_scale(lean_ekf_t *filter, float accel_x, float forward,
                                  uint32_t dt_ms) {
    const float pitch = filter->state[PITCH];
    const float expected_x = cosf(pitch) * forward + sinf(pitch) * GRAVITY_M_S2;
    const float residual = accel_x - expected_x;
    const float weight = dt_ms / (PITCH_RESIDUAL_AVERAGE_MS + dt_ms);
    filter->longitudinal_residual_m_s2 += weight * (residual - filter->longitudinal_residual_m_s2);
    const float fraction = (fabsf(filter->longitudinal_residual_m_s2) - PITCH_RESIDUAL_START_M_S2) /
                           (PITCH_RESIDUAL_WIDTH_M_S2);
    const float blend = fminf(1.0f, fmaxf(0.0f, fraction));
    return 1.0f + (PITCH_MAX_R_SCALE - 1.0f) * blend * blend;
}

/**
 * @brief Check whether the last accepted GPS velocity is fresh.
 * @param filter Filter state.
 * @param now_ms Current device uptime in milliseconds.
 * @return True if a valid velocity was received within the age limit.
 */
#ifndef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
static bool recent_gps(const lean_ekf_t *filter, uint32_t now_ms) {
    return filter->gps_valid && now_ms - filter->gps_ms <= GPS_MAX_AGE_MS;
}

#endif
static void finish_wheelie(lean_ekf_t *filter) {
    if (filter->wheelie.wheelie_duration_ms >= WHEELIE_MIN_DURATION_MS) {
        ++filter->wheelie.wheelie_count;
        filter->last_wheelie.peak_pitch_deg = filter->wheelie.wheelie_peak_pitch_deg;
        filter->last_wheelie.duration_ms = filter->wheelie.wheelie_duration_ms;
        filter->last_wheelie.distance_m = filter->wheelie.wheelie_distance_m;
    } else {
        filter->wheelie.wheelie_peak_pitch_deg = filter->last_wheelie.peak_pitch_deg;
        filter->wheelie.wheelie_duration_ms = filter->last_wheelie.duration_ms;
        filter->wheelie.wheelie_distance_m = filter->last_wheelie.distance_m;
    }
    filter->wheelie.wheelie_active = false;
    filter->wheelie_exit_ms = 0;
    filter->wheelie_lift_recent = false;
}

/** Classify the predicted attitude before accelerometer correction can pull it down. */
static void update_wheelie(lean_ekf_t *filter, uint32_t now_ms, uint32_t dt_ms,
                           float gyro_y, float speed_mps) {
    lean_wheelie_t *wheelie = &filter->wheelie;
    const float pitch_deg = filter->state[PITCH] / LEAN_DEG_TO_RAD;
    const float abs_roll_deg = fabsf(filter->state[ROLL]) / LEAN_DEG_TO_RAD;
    const float relative_pitch = pitch_deg - filter->road_pitch_baseline_deg;
    wheelie->wheelie_current_pitch_deg = relative_pitch;
    if (wheelie->wheelie_active) {
        if (relative_pitch > CONFIG_MT07_WHEELIE_EXIT_PITCH_DEG &&
            speed_mps > (CONFIG_MT07_WHEELIE_EXIT_SPEED_MM_S * 0.001f)) {
            filter->wheelie_exit_ms = 0;
            wheelie->wheelie_duration_ms += dt_ms;
            wheelie->wheelie_distance_m += speed_mps * (dt_ms * 0.001f);
            wheelie->wheelie_peak_pitch_deg = fmaxf(wheelie->wheelie_peak_pitch_deg, relative_pitch);
        } else {
            filter->wheelie_exit_ms += dt_ms;
            if (filter->wheelie_exit_ms >= WHEELIE_EXIT_DEBOUNCE_MS) {
                finish_wheelie(filter);
            }
        }
        return;
    }

    if (gyro_y > (CONFIG_MT07_WHEELIE_ENTRY_RATE_MRAD_S * 0.001f)) {
        filter->wheelie_lift_ms = now_ms;
        filter->wheelie_lift_recent = true;
    } else if (now_ms - filter->wheelie_lift_ms > WHEELIE_LIFT_WINDOW_MS) {
        filter->wheelie_lift_recent = false;
    }
    if (filter->wheelie_lift_recent && speed_mps > (CONFIG_MT07_WHEELIE_ENTRY_SPEED_MM_S * 0.001f) &&
        (relative_pitch > CONFIG_MT07_WHEELIE_ENTRY_PITCH_DEG ||
         pitch_deg > CONFIG_MT07_WHEELIE_ENTRY_ABSOLUTE_PITCH_DEG) &&
        abs_roll_deg < CONFIG_MT07_WHEELIE_ENTRY_MAX_ROLL_DEG) {
        wheelie->wheelie_active = true;
        wheelie->wheelie_peak_pitch_deg = relative_pitch;
        wheelie->wheelie_duration_ms = 0;
        wheelie->wheelie_distance_m = 0.0f;
    } else if (fabsf(gyro_y) < (CONFIG_MT07_WHEELIE_GRADE_MAX_RATE_MRAD_S * 0.001f) &&
               abs_roll_deg < CONFIG_MT07_WHEELIE_GRADE_MAX_ROLL_DEG) {
        filter->road_pitch_baseline_deg += relative_pitch * (dt_ms / (ROAD_PITCH_AVERAGE_MS + dt_ms));
    }
}

/**
 * @brief Qualify gravity aiding after uninterrupted stillness or straight motion.
 * @param[in,out] filter Filter state and quiet-window tracker.
 * @param now_ms Current IMU timestamp in milliseconds.
 * @param gps_usable True when GPS acceleration is fresh and valid.
 * @param gyro Body angular rates in rad/s with stationary Z bias removed.
 * @param accel_norm Raw specific-force magnitude in m/s².
 * @return True when gravity is eligible to correct the estimate.
 */
static bool gravity_fallback_ready(lean_ekf_t *filter, uint32_t now_ms, bool gps_usable,
                                   const float gyro[3], float accel_norm) {
    const bool settled = !gps_usable && !filter->dynamic_hold_active &&
                         fabsf(gyro[0]) < (CONFIG_MT07_EKF_GRAVITY_FALLBACK_MAX_ROLL_MRAD_S / 1000.0f) &&
                         fabsf(gyro[1]) < (CONFIG_MT07_EKF_GRAVITY_FALLBACK_MAX_PITCH_MRAD_S / 1000.0f) &&
                         fabsf(gyro[2]) < (CONFIG_MT07_EKF_GRAVITY_FALLBACK_MAX_YAW_MRAD_S / 1000.0f) &&
                         fabsf(accel_norm - GRAVITY_M_S2) < GRAVITY_QUIET_BAND_M_S2;
    if (settled && !filter->gravity_quiet_tracking) {
        filter->gravity_quiet_since_ms = now_ms;
    }
    filter->gravity_quiet_tracking = settled;
    return settled && now_ms - filter->gravity_quiet_since_ms >= GRAVITY_QUIET_MS;
}

/**
 * @brief Prepare a full GPS recovery after an outage or attitude reset.
 * @param[in,out] filter Filter state.
 */
static void reset_gps_recovery(lean_ekf_t *filter) {
    filter->gps_aiding_active = false;
    filter->gps_recovery_elapsed_ms = 0;
    filter->gps_recovery_after_hold = false;
    filter->gps_recovery_duration_ms = GPS_OUTAGE_RECOVERY_MS;
}

#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
void lean_ekf_wheel(lean_ekf_t *f, velocity_source_t source, float speed) {
    if (source != VV_FRONT && source != VV_REAR) return;
    f->pending_speed[source] = speed;
    f->pending_mask |= 1u << source;
}

void lean_ekf_gps(lean_ekf_t *f, uint32_t now, uint32_t epoch,
                  float north, float east, bool valid) {
    if (!valid) {
        f->gps_valid = false;
        f->pending_mask &= ~(1u << VV_GNSS);
        f->velocity.active &= ~(1u << VV_GNSS);
        return;
    }
    if (f->gps_valid && epoch == f->gps_epoch_ms) return;
    f->gps_ms = now;
    f->gps_epoch_ms = epoch;
    f->gps_valid = true;
    f->pending_speed[VV_GNSS] = hypotf(north, east);
    f->pending_mask |= 1u << VV_GNSS;
}

// All arrivals are quantized to the consuming IMU tick, never mixed across clocks.
static void update_velocity(lean_ekf_t *f, uint32_t now) {
    vehicle_velocity_t *v = &f->velocity;
    const velocity_noise_t *noise = &velocity_default_noise;
    velocity_predict(v, noise, now);
    if (f->wheelie.wheelie_active) {
        f->pending_mask &= ~(1u << VV_FRONT);
        v->seen &= ~(1u << VV_FRONT);
        v->active &= ~(1u << VV_FRONT);
        v->disagreement = false;
    }
    if ((int32_t)(now - f->gps_ms) > GPS_MAX_AGE_MS)
        f->pending_mask &= ~(1u << VV_GNSS);
    // GNSS goes first when sources arrive together.
    for (int i = VV_GNSS; i >= VV_FRONT; --i) {
        if (f->pending_mask & (1u << i))
            velocity_observe(v, noise, now, i, f->pending_speed[i]);
    }
    f->pending_mask = 0;
    f->speed_m_s = v->active ? v->speed : 0;
    f->forward_m_s2 = v->active ? v->acceleration : 0;
    if (v->active)
        f->gps_moving = v->speed >= CONFIG_MT07_EKF_GPS_MOVING_SPEED_MM_S * 0.001f;
    // Unresolved disagreement without a ground reference cannot support tilt.
    f->acceleration_valid = v->active && v->speed >= GPS_AID_MIN_SPEED_M_S &&
        (!v->disagreement || (v->active & (1u << VV_GNSS))) &&
        v->paa < 16.0f && fabsf(v->acceleration) <= CONFIG_MT07_EKF_GPS_MAX_ACCEL_M_S2;
}
#else
static uint32_t gps_elapsed_ms(uint32_t now, uint32_t then) {
    return now >= then ? now - then : GPS_WEEK_MS - then + now;
}

// Keep the two-fix estimate until a continuous window of moving fixes is available.
static void update_speed_fit(lean_ekf_t *filter, uint32_t epoch_ms, float speed) {
    enum { window = CONFIG_MT07_EKF_GPS_SPEED_WINDOW };
    _Static_assert(window >= 2 && window <= sizeof(filter->speed_history) /
                  sizeof(filter->speed_history[0]), "Invalid speed regression window");
    if (window == 2) return;
    if (!filter->acceleration_valid) filter->speed_count = 0;
    if (speed < GPS_AID_MIN_SPEED_M_S) return;
    if (filter->speed_count == window) {
        memmove(filter->speed_history, filter->speed_history + 1,
                (window - 1) * sizeof(filter->speed_history[0]));
        --filter->speed_count;
    }
    const unsigned next = filter->speed_count++;
    filter->speed_history[next].epoch_ms = epoch_ms;
    filter->speed_history[next].speed_m_s = speed;
    if (filter->speed_count < window) return;

    // Relative epochs preserve millisecond resolution across GPS week rollover.
    // Accepted pairs are at least 50 ms apart, so the time variance is positive.
    double sum_t = 0, sum_v = 0, sum_tv = 0, sum_tt = 0;
    for (unsigned i = window; i-- > 0;) {
        const double t = -0.001 * gps_elapsed_ms(epoch_ms, filter->speed_history[i].epoch_ms);
        const double v = filter->speed_history[i].speed_m_s;
        sum_t += t;
        sum_v += v;
        sum_tv += t * v;
        sum_tt += t * t;
    }
    filter->forward_m_s2 = (float)((window * sum_tv - sum_t * sum_v) /
                                  (window * sum_tt - sum_t * sum_t));
}

void lean_ekf_gps(lean_ekf_t *filter, uint32_t timestamp_ms, uint32_t epoch_ms,
                  float north_m_s, float east_m_s, bool valid) {
    if (!valid) {
        filter->speed_count = 0;
        filter->gps_valid = false;
        filter->acceleration_valid = false;
        reset_gps_recovery(filter);
        return;
    }
    if (filter->gps_valid && epoch_ms == filter->gps_epoch_ms) {
        return;
    }
    const uint32_t dt_ms = gps_elapsed_ms(epoch_ms, filter->gps_epoch_ms);
    const uint32_t period_ms = 1000u / CONFIG_MT07_GPS_UPDATE_RATE_HZ;
    const uint32_t max_pair_ms = period_ms > 200 ? 2 * period_ms : 400;
    const bool consecutive = recent_gps(filter, timestamp_ms) && dt_ms >= 50 && dt_ms <= max_pair_ms;
    const float speed = hypotf(north_m_s, east_m_s);
    const float mid_north = 0.5f * (north_m_s + filter->north_m_s);
    const float mid_east = 0.5f * (east_m_s + filter->east_m_s);
    const float mid_speed = hypotf(mid_north, mid_east);
    if (consecutive && speed >= GPS_AID_MIN_SPEED_M_S && filter->speed_m_s >= GPS_AID_MIN_SPEED_M_S &&
        mid_speed >= GPS_AID_MIN_SPEED_M_S) {
        const float dt = dt_ms * 0.001f;
        const float a_north = (north_m_s - filter->north_m_s) / dt;
        const float a_east = (east_m_s - filter->east_m_s) / dt;
        const float velocity_tolerance = GPS_VELOCITY_TOLERANCE_M_S +
                                         0.5f * GPS_JERK_ALLOWANCE_M_S3 * dt * dt;
        if (filter->acceleration_valid &&
            dt * hypotf(a_north - filter->north_accel_m_s2, a_east - filter->east_accel_m_s2) >
                velocity_tolerance) {
            // Keep the accepted fix so a single spike cannot corrupt two velocity differences.
            return;
        }
        if (hypotf(a_north, a_east) <= CONFIG_MT07_EKF_GPS_MAX_ACCEL_M_S2) {
            // Project the velocity derivative along the direction of travel.
            const float forward = (a_north * mid_north + a_east * mid_east) / mid_speed;
            const float gain = filter->acceleration_valid ? dt / ((CONFIG_MT07_EKF_GPS_ACCEL_FILTER_MS * 0.001f) + dt) : 1.0f;
            filter->forward_m_s2 += gain * (forward - filter->forward_m_s2);
            filter->north_accel_m_s2 = a_north;
            filter->east_accel_m_s2 = a_east;
            filter->acceleration_valid = true;
        } else {
            filter->acceleration_valid = false;
        }
    } else {
        filter->acceleration_valid = false;
    }
    if (!filter->acceleration_valid) {
        reset_gps_recovery(filter);
    }
    update_speed_fit(filter, epoch_ms, speed);
    filter->gps_ms = timestamp_ms;
    filter->gps_epoch_ms = epoch_ms;
    filter->north_m_s = north_m_s;
    filter->east_m_s = east_m_s;
    filter->speed_m_s = speed;
    filter->gps_valid = true;
    filter->gps_moving = speed >= (CONFIG_MT07_EKF_GPS_MOVING_SPEED_MM_S * 0.001f);
}

#endif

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

    const float angle_q = (CONFIG_MT07_EKF_Q_ANGLE_MICRO * 1e-6f);
    const float bias_q = (CONFIG_MT07_EKF_Q_BIAS_MICRO * 1e-6f);
    const float noise[STATE_COUNT] = {angle_q, angle_q, bias_q, bias_q};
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
 * @param[in] min_variance_ratio Minimum ratio of measurement to prediction variance.
 */
static void correct_axis(lean_ekf_t *filter, float measured, unsigned axis,
                         float forward, float right, float variance, float min_variance_ratio) {
    const float sr = sinf(filter->state[ROLL]);
    const float cr = cosf(filter->state[ROLL]);
    const float sp = sinf(filter->state[PITCH]);
    const float cp = cosf(filter->state[PITCH]);

    // Rotate the horizontal acceleration and gravity into the body frame.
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
    float prediction_variance = 0.0f;
    for (unsigned i = 0; i < STATE_COUNT; ++i) {
        for (unsigned j = 0; j < STATE_COUNT; ++j) {
            ph[i] += filter->covariance[i][j] * h[axis][j];
        }
        prediction_variance += h[axis][i] * ph[i];
    }
    const float innovation_variance = prediction_variance +
        fmaxf(variance, prediction_variance * min_variance_ratio);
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

static void reset_quiet_window(lean_ekf_t *filter) {
    filter->quiet_ms = 0;
    filter->quiet_samples = 0;
    filter->gyro_z_bias_rad_s = 0.0f;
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
    if (!quiet) {
        reset_quiet_window(filter);
        return false;
    }
    // At rest, the mean body Z rate is a fixed offset outside the four EKF states.
    ++filter->quiet_samples;
    filter->gyro_z_bias_rad_s += (gyro[2] - filter->gyro_z_bias_rad_s) / filter->quiet_samples;
    filter->quiet_ms += dt_ms;
    if (filter->quiet_ms < CONFIG_MT07_IMU_STARTUP_BIAS_MS) {
        return false;
    }

    lean_gravity_angles(accel, &filter->state[ROLL], &filter->state[PITCH]);
    if (fabsf(filter->state[PITCH]) > MAX_PITCH_RAD) {
        reset_quiet_window(filter);
        return false;
    }
    filter->state[BIAS_X] = gyro[0];
    filter->state[BIAS_Y] = gyro[1];
    memset(filter->covariance, 0, sizeof(filter->covariance));
    filter->covariance[ROLL][ROLL] = (CONFIG_MT07_EKF_INITIAL_ANGLE_VARIANCE_MICRO * 1e-6f);
    filter->covariance[PITCH][PITCH] = (CONFIG_MT07_EKF_INITIAL_ANGLE_VARIANCE_MICRO * 1e-6f);
    filter->covariance[BIAS_X][BIAS_X] = (CONFIG_MT07_EKF_INITIAL_BIAS_VARIANCE_MICRO * 1e-6f);
    filter->covariance[BIAS_Y][BIAS_Y] = (CONFIG_MT07_EKF_INITIAL_BIAS_VARIANCE_MICRO * 1e-6f);
    filter->road_pitch_baseline_deg = filter->state[PITCH] / LEAN_DEG_TO_RAD;
    filter->wheelie.wheelie_current_pitch_deg = 0.0f;
    filter->initialized = true;
    return true;
}

void lean_ekf_reset_attitude(lean_ekf_t *filter) {
    if (filter->wheelie.wheelie_active) {
        finish_wheelie(filter);
    }
    filter->wheelie_lift_recent = false;
    filter->correction_phase_ms = 0;
    filter->correction_aiding = LEAN_GYRO_ONLY;
    filter->initialized = false;
    filter->previous_accel_valid = false;
    filter->accel_average_valid = false;
    filter->longitudinal_residual_m_s2 = 0.0f;
    reset_quiet_window(filter);
    filter->gravity_quiet_tracking = false;
    filter->dynamic_hold_until_ms = 0;
    filter->dynamic_hold_active = false;
    reset_gps_recovery(filter);
}

bool lean_ekf_update(lean_ekf_t *filter, uint32_t timestamp_ms, const float accel[3],
                     const float raw_gyro[3], lean_estimate_t *estimate) {
    uint32_t dt_ms = timestamp_ms - filter->imu_ms;
    filter->imu_ms = timestamp_ms;
    if (dt_ms > CONFIG_MT07_EKF_MAX_IMU_GAP_MS) {
        lean_ekf_reset_attitude(filter);
        dt_ms = 0;
    }

    // Use raw rates during initialization and correct Z once for every subsequent use.
    const float gyro[3] = {raw_gyro[0], raw_gyro[1],
                           raw_gyro[2] - (filter->initialized ? filter->gyro_z_bias_rad_s : 0.0f)};
    const float accel_norm = norm3(accel);
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
    update_velocity(filter, timestamp_ms);
    const bool gps_recent = filter->velocity.active != 0;
#else
    const bool gps_recent = recent_gps(filter, timestamp_ms);
#endif
    const bool quiet = !filter->gps_moving &&
                       fabsf(accel_norm - GRAVITY_M_S2) < (CONFIG_MT07_IMU_STARTUP_ACCEL_BAND_MM_S2 * 0.001f) &&
                       norm3(gyro) < (CONFIG_MT07_IMU_STARTUP_MAX_GYRO_MRAD_S * 0.001f);
    lean_aiding_t aiding = LEAN_GYRO_ONLY;
    if (!filter->initialized) {
        if (!initialize(filter, accel, gyro, quiet, dt_ms)) {
            return false;
        }
        aiding = LEAN_GRAVITY_AIDED;
    } else if (dt_ms != 0) {
        // Keep prediction and all gates at IMU rate. Discard missed slots after
        // a gap rather than applying multiple corrections to one observation.
        filter->correction_phase_ms += dt_ms;
        const bool correction_due = filter->correction_phase_ms >= CORRECTION_PERIOD_MS;
        filter->correction_phase_ms %= CORRECTION_PERIOD_MS;
        const float roll_rate = predict(filter, gyro, dt_ms * 0.001f);
        update_wheelie(filter, timestamp_ms, dt_ms, gyro[1],
                      gps_recent ? filter->speed_m_s : 0.0f);
        if (fabsf(roll_rate) > DYNAMIC_ROLL_RATE_RAD_S) {
            filter->dynamic_hold_until_ms = timestamp_ms + DYNAMIC_HOLD_MS;
            filter->dynamic_hold_active = true;
        }
        filter->dynamic_hold_active = filter->dynamic_hold_active &&
            (int32_t)(filter->dynamic_hold_until_ms - timestamp_ms) > 0;

        // After a rapid roll, GPS acceleration can still describe the previous maneuver.
        const bool gps_usable = gps_recent && filter->acceleration_valid;
        const bool gps_aided = !filter->dynamic_hold_active && gps_usable;
        const bool gravity_aided = gravity_fallback_ready(filter, timestamp_ms, gps_usable,
                                                          gyro, accel_norm);
        if (!gps_usable || filter->gps_recovery_duration_ms == 0) {
            reset_gps_recovery(filter);
        } else if (!gps_aided && filter->gps_aiding_active) {
            filter->gps_recovery_after_hold = true;
            filter->gps_recovery_duration_ms = GPS_HOLD_RECOVERY_MS;
        }
        const uint32_t recovery_ms = filter->gps_recovery_duration_ms;
        if (!gps_aided || !filter->gps_aiding_active) {
            filter->gps_recovery_elapsed_ms = 0;
        } else if (filter->gps_recovery_elapsed_ms < recovery_ms) {
            filter->gps_recovery_elapsed_ms += dt_ms;
            if (filter->gps_recovery_elapsed_ms > recovery_ms) {
                filter->gps_recovery_elapsed_ms = recovery_ms;
            }
        }
        filter->gps_aiding_active = gps_aided;
        const float recovery = (float)filter->gps_recovery_elapsed_ms / recovery_ms;
        const float blend = recovery * recovery * (3.0f - 2.0f * recovery);
        const float start_scale = filter->gps_recovery_after_hold ?
            GPS_HOLD_RECOVERY_R_SCALE : GPS_OUTAGE_RECOVERY_R_SCALE;
        const float gps_r_scale = start_scale - (start_scale - 1.0f) * blend;
        const float forward = gps_aided ? filter->forward_m_s2 : 0.0f;
        float right = 0.0f;
        if (gps_aided) {
            const float roll = filter->state[ROLL];
            const float pitch = filter->state[PITCH];
            const float q = gyro[1] - filter->state[BIAS_Y];
            // Resolve body gyro rates into heading rate about navigation down.
            const float yaw_rate = (sinf(roll) * q + cosf(roll) * gyro[2]) / cosf(pitch);
            right = filter->speed_m_s * yaw_rate;
        }
        const float expected_norm = sqrtf(forward * forward + right * right +
                                          GRAVITY_M_S2 * GRAVITY_M_S2);
        // Pair adjacent 200 Hz observations only. Allow +/-2 ms of timestamp jitter.
        // Clear eligibility first so shocks, holds and failed gates break the pair.
        const bool pair = filter->previous_accel_valid && dt_ms >= 3 && dt_ms <= 7;
        filter->previous_accel_valid = false;
        if (fabsf(accel_norm - expected_norm) <= ACCEL_IMPULSE_ERROR_M_S2) {
            const float r_pitch_scale = pitch_variance_scale(filter, accel[0], forward, dt_ms);
            float measured_accel[3];
            accel_for_correction(filter, accel, dt_ms, measured_accel);
            const float measured_norm = norm3(measured_accel);
            const bool gps_correction = gps_aided && (quiet || fabsf(measured_norm - expected_norm) < (CONFIG_MT07_EKF_ACCEL_GPS_ERROR_MM_S2 * 0.001f));
            if (gps_correction || gravity_aided) {
                // Suppress alternating vibration before 100 Hz correction. Retain the
                // unpaired input on every tick so this stays a two-tap FIR.
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const float current = measured_accel[axis];
                    if (correction_due && pair) {
                        measured_accel[axis] = 0.5f * (current + filter->previous_accel[axis]);
                    }
                    filter->previous_accel[axis] = current;
                }
                filter->previous_accel_valid = true;
            }
            if (!correction_due) {
                // Keep BLE from alternating aided/gyro-only on prediction ticks.
                if ((gps_correction && filter->correction_aiding == LEAN_GPS_AIDED) ||
                    (gravity_aided && filter->correction_aiding == LEAN_GRAVITY_AIDED)) {
                    aiding = filter->correction_aiding;
                }
            } else if (gps_correction || gravity_aided) {
                float base_variance = gps_aided ? (CONFIG_MT07_EKF_R_GPS_TEN_THOUSANDTHS * 0.0001f) * gps_r_scale : GRAVITY_FALLBACK_VARIANCE;
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
                if (gps_aided) {
                    const vehicle_velocity_t *v = &filter->velocity;
                    // Project velocity uncertainty through lateral acceleration = v * yaw rate.
                    const float rate = right / v->speed;
                    base_variance += v->paa + rate * rate * v->pvv;
                    if (!(v->active & (1u << VV_GNSS)) || v->disagreement) base_variance *= 2;
                }
#endif
                const float measurement_variance = base_variance *
                    (filter->wheelie.wheelie_active ? WHEELIE_R_SCALE : 1.0f);
                // Bound how much of each innovation is applied after a long outage.
                const float min_variance_ratio = gravity_aided ? GRAVITY_CORRECTION_MS / fmaxf(dt_ms, CORRECTION_PERIOD_MS) : 0.0f;
                // Body X is the pitch-only row of the acceleration Jacobian.
                correct_axis(filter, measured_accel[0], 0, forward, right,
                             measurement_variance * r_pitch_scale, min_variance_ratio);
                for (unsigned axis = 1; axis < 3; ++axis) {
                    correct_axis(filter, measured_accel[axis], axis, forward, right,
                                 measurement_variance, min_variance_ratio);
                }
                aiding = gps_aided ? LEAN_GPS_AIDED : LEAN_GRAVITY_AIDED;
            }
        }
    }

    if (!isfinite(filter->state[ROLL]) || !isfinite(filter->state[PITCH]) ||
        fabsf(filter->state[PITCH]) > MAX_PITCH_RAD) {
        lean_ekf_reset_attitude(filter);
        return false;
    }

    filter->wheelie.wheelie_current_pitch_deg =
        filter->state[PITCH] / LEAN_DEG_TO_RAD - filter->road_pitch_baseline_deg;
    filter->correction_aiding = aiding;
    *estimate = (lean_estimate_t) {
        .timestamp_ms = timestamp_ms,
        .roll_rad = remainderf(filter->state[ROLL], 2.0f * PI_RAD),
        .pitch_rad = filter->state[PITCH],
        .aiding = aiding,
        .wheelie = filter->wheelie,
    };
    return true;
}
