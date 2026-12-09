#include "live_ekf_sim.h"
#include "sim_imu.h"

#include <string.h>

#define TWO_PI 6.283185307179586f
#define DT_S (LIVE_STEP_MS * 0.001f)

static float clamp(float value, float low, float high) {
    return fminf(high, fmaxf(low, value));
}

static void update_gps(live_sim_t *sim, const live_controls_t *controls) {
    const uint32_t now = sim->time_ms;
    if (controls->gps_dropout) {
        /* A tunnel stops delivery. The production EKF expires its last fix normally. */
        sim->pending_count = 0;
        return;
    }

    if (now % LIVE_GPS_PERIOD_MS == 0) {
        uint32_t receive_ms = now + controls->gps_latency_ms;
        if (sim->pending_count) {
            const uint32_t previous = sim->pending[sim->pending_count - 1].receive_ms;
            if ((int32_t)(receive_ms - previous) < 0) {
                receive_ms = previous;
            }
        }
        sim->pending[sim->pending_count++] = (live_fix_t) {
            .epoch_ms = now % 604800000u,
            .receive_ms = receive_ms,
            .north = sim->speed_m_s * cosf(sim->heading),
            .east = sim->speed_m_s * sinf(sim->heading),
        };
    }
    while (sim->pending_count && (int32_t)(now - sim->pending[0].receive_ms) >= 0) {
        const live_fix_t fix = sim->pending[0];
        lean_ekf_gps(&sim->filter, now, fix.epoch_ms, fix.north, fix.east, true);
        --sim->pending_count;
        memmove(sim->pending, sim->pending + 1, sim->pending_count * sizeof(live_fix_t));
    }
}

live_sample_t live_sim_step(live_sim_t *sim, const live_controls_t *controls) {
    sim->time_ms += LIVE_STEP_MS;
    if (controls->reset) {
        sim->filter = (lean_ekf_t){0};
        sim->gyro_bias[0] = sim->gyro_bias[1] = 0.0f;
        sim->pending_count = 0;
        sim->wheelie_elapsed_ms = 0;
    }
    if (controls->bump) {
        sim->bump_steps = 2;
    }
    if (controls->wheelie && !sim->wheelie_elapsed_ms) {
        sim->wheelie_elapsed_ms = LIVE_STEP_MS;
    }

    /* A damped roll response with bounded rate and acceleration. */
    const float roll_error = controls->target_roll_deg * LEAN_DEG_TO_RAD - sim->roll;
    const float roll_accel = clamp(36.0f * roll_error - 12.0f * sim->roll_rate, -8.0f, 8.0f);
    const float max_roll_rate = 105.0f * LEAN_DEG_TO_RAD;
    sim->roll_rate = clamp(sim->roll_rate + DT_S * roll_accel, -max_roll_rate, max_roll_rate);
    sim->roll += DT_S * sim->roll_rate;

    /* The speed slider sets cruise. Manual acceleration overrides it while nonzero. */
    const float cruise_accel = clamp((controls->target_speed_kmh / 3.6f - sim->speed_m_s) * 1.8f,
                                    -4.0f, 3.2f);
    const float requested_accel = controls->longitudinal_m_s2 == 0.0f ?
        cruise_accel : controls->longitudinal_m_s2;
    const float previous_speed = sim->speed_m_s;
    sim->speed_m_s = clamp(previous_speed + DT_S * requested_accel, 0.0f, 50.0f);
    const float forward = (sim->speed_m_s - previous_speed) / DT_S;
    const float wheelie_lift = sim_wheelie_lift_deg(sim->wheelie_elapsed_ms);
    if (sim->wheelie_elapsed_ms) {
        sim->wheelie_elapsed_ms += LIVE_STEP_MS;
        if (sim->wheelie_elapsed_ms >= SIM_WHEELIE_DURATION_MS) {
            sim->wheelie_elapsed_ms = 0;
        }
    }
    const float pitch_target = LEAN_DEG_TO_RAD * (0.75f * forward + wheelie_lift);
    const float pitch_rate = (pitch_target - sim->pitch) / 0.26f;
    sim->pitch += DT_S * pitch_rate;

    /* At road speed, lean asks for a coordinated turn. Heading responds with lag. */
    const float turn_speed = clamp(sim->speed_m_s / 5.0f, 0.0f, 1.0f);
    const float yaw_target = LEAN_GRAVITY_M_S2 * tanf(sim->roll) * turn_speed /
                             fmaxf(sim->speed_m_s, 5.0f);
    sim->yaw_rate += DT_S * (yaw_target - sim->yaw_rate) / 0.18f;
    sim->heading = remainderf(sim->heading + DT_S * sim->yaw_rate, TWO_PI);
    const float right = sim->speed_m_s * sim->yaw_rate;
    update_gps(sim, controls);

    float upward = 0.0f;
    if (sim->bump_steps) {
        const float phase = (2u - sim->bump_steps) * (TWO_PI / 2.0f);
        upward = 1.25f * LEAN_GRAVITY_M_S2 * (cosf(2.0f * phase) - cosf(phase));
        --sim->bump_steps;
    }
    float accel[3];
    sim_body_specific_force(sim->roll, sim->pitch, forward, right, upward, accel);
    const float sr = sinf(sim->roll), cr = cosf(sim->roll), cp = cosf(sim->pitch);
    for (unsigned axis = 0; axis < 2; ++axis) {
        const float drift = controls->bias_drift_deg_s2[axis] * LEAN_DEG_TO_RAD;
        const float limit = 8.0f * LEAN_DEG_TO_RAD;
        sim->gyro_bias[axis] = clamp(sim->gyro_bias[axis] + DT_S * drift, -limit, limit);
    }
    float gyro[3] = {
        sim->roll_rate - sim->yaw_rate * sinf(sim->pitch) + sim->gyro_bias[0],
        cr * pitch_rate + sr * cp * sim->yaw_rate + sim->gyro_bias[1],
        -sr * pitch_rate + cr * cp * sim->yaw_rate,
    };
    for (unsigned axis = 0; axis < 3; ++axis) {
        const float seconds = (sim->time_ms % 1000u) * 0.001f;
        const float phase = TWO_PI * (85.0f * seconds + axis / 3.0f);
        accel[axis] += 2.5f * controls->vibration * sinf(phase);
        gyro[axis] += 0.015f * controls->vibration * cosf(phase);
        accel[axis] = sim_quantize_imu(accel[axis], LEAN_BMI270_ACCEL_SCALE) * LEAN_BMI270_ACCEL_SCALE;
        gyro[axis] = sim_quantize_imu(gyro[axis], LEAN_BMI270_GYRO_SCALE) * LEAN_BMI270_GYRO_SCALE;
    }
    lean_estimate_t estimate = {0};
    const bool valid = lean_ekf_update(&sim->filter, sim->time_ms, accel, gyro, &estimate);
    return (live_sample_t) {
        .true_roll_deg = sim->roll / LEAN_DEG_TO_RAD,
        .true_pitch_deg = sim->pitch / LEAN_DEG_TO_RAD,
        .roll_deg = estimate.roll_rad / LEAN_DEG_TO_RAD,
        .pitch_deg = estimate.pitch_rad / LEAN_DEG_TO_RAD,
        .bias_x_deg_s = valid ? sim->filter.state[2] / LEAN_DEG_TO_RAD : 0.0f,
        .speed_kmh = sim->speed_m_s * 3.6f,
        .longitudinal_m_s2 = forward,
        .aiding = estimate.aiding,
        .valid = valid,
        .gps_aided = sim->filter.gps_aiding_active,
        .dynamic_hold = sim->filter.dynamic_hold_active,
        .bump = upward > 0.0f,
        .wheelie = sim->filter.wheelie,
    };
}
