#include "lean_ekf.h"
#include "sdkconfig.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#define G 9.80665f
#define RAD_PER_DEG 0.0174532925199433f

static void gravity_sample(float roll, float pitch, float accel[3]) {
    accel[0] = G * sinf(pitch);
    accel[1] = -G * cosf(pitch) * sinf(roll);
    accel[2] = -G * cosf(pitch) * cosf(roll);
}

static void test_static_and_gap(void) {
    lean_ekf_t filter = {0};
    lean_estimate_t estimate;
    float accel[3];
    const float gyro[3] = {0.01f, -0.02f, 0.035f};
    const float roll = -18.0f * RAD_PER_DEG;
    const float pitch = 7.0f * RAD_PER_DEG;
    gravity_sample(roll, pitch, accel);
    assert(!lean_ekf_update(&filter, 0, accel, gyro, &estimate));
    for (uint32_t t = 10; t <= 2500; t += 10) {
        lean_ekf_update(&filter, t, accel, gyro, &estimate);
    }
    assert(estimate.aiding == LEAN_GRAVITY_AIDED);
    assert(fabsf(estimate.roll_rad - roll) < 0.2f * RAD_PER_DEG);
    assert(fabsf(estimate.pitch_rad - pitch) < 0.2f * RAD_PER_DEG);
    assert(!lean_ekf_update(&filter, 2700, accel, gyro, &estimate));
}

static void test_stationary_z_bias(void) {
    lean_ekf_t filter = {0};
    lean_estimate_t e;
    const float accel[] = {0, 0, -G};
    float gyro[] = {0, 0, -0.04f};
    for (unsigned t = 0; t < 300; t += 10)
        assert(!lean_ekf_update(&filter, t, accel, gyro, &e));
    gyro[2] = 0.2f; // Motion invalidates the first window.
    assert(!lean_ekf_update(&filter, 300, accel, gyro, &e));
    for (unsigned t = 310; t <= 800; t += 10) {
        gyro[2] = t % 20 ? 0.02f : 0.04f;
        assert(lean_ekf_update(&filter, t, accel, gyro, &e) == (t == 800));
    }
    assert(fabsf(filter.gyro_z_bias_rad_s - 0.03f) < 1e-6f);
    gyro[2] = 0.03f;
    for (unsigned t = 810; t <= 5000; t += 10) {
        if (t % 100 == 0) lean_ekf_gps(&filter, t, t, 30, 0, true);
        assert(lean_ekf_update(&filter, t, accel, gyro, &e));
        assert(fabsf(e.roll_rad) < 0.01f * RAD_PER_DEG);
    }
    assert(e.aiding == LEAN_GPS_AIDED);
    lean_ekf_gps(&filter, 5100, 5100, 0, 0, true);
    gyro[2] = -0.025f;
    assert(!lean_ekf_update(&filter, 5200, accel, gyro, &e));
    for (unsigned t = 5210; t <= 5700; t += 10)
        assert(lean_ekf_update(&filter, t, accel, gyro, &e) == (t == 5700));
    assert(fabsf(filter.gyro_z_bias_rad_s + 0.025f) < 1e-6f);
}

static void test_supported_turn(float yaw_rate) {
    lean_ekf_t filter = {0};
    lean_estimate_t estimate;
    const float initial_accel[3] = {0.0f, 0.0f, -G};
    const float bias[3] = {0.011f, -0.008f, -0.03f};
    for (uint32_t t = 0; t < 1000; t += 10) {
        lean_ekf_update(&filter, t, initial_accel, bias, &estimate);
    }
    assert(filter.initialized);

    const float speed = 12.0f;
    const float lateral = speed * yaw_rate;
    const float roll = atanf(lateral / G);
    const float accel[3] = {0.0f, 0.0f, -hypotf(lateral, G)};
    const float gyro[3] = {bias[0], bias[1] + yaw_rate * sinf(roll), bias[2] + yaw_rate * cosf(roll)};
    for (uint32_t t = 1000; t <= 8000; t += 10) {
        if (t <= 7400 && t % 100 == 0) {
            const float heading = yaw_rate * (t - 1000) * 0.001f;
            lean_ekf_gps(&filter, t, t, speed * cosf(heading), speed * sinf(heading), true);
        }
        assert(lean_ekf_update(&filter, t, accel, gyro, &estimate));
        if (t == 7400) {
            assert(estimate.aiding == LEAN_GPS_AIDED);
            assert(fabsf(estimate.roll_rad - roll) < 2.0f * RAD_PER_DEG);
        }
    }
    assert(estimate.aiding == LEAN_GYRO_ONLY);
    assert(fabsf(estimate.roll_rad - roll) < 2.0f * RAD_PER_DEG);
}

static void test_dynamic_hold(void) {
    const uint32_t start = UINT32_MAX - 449u;
    const float steady_gyro[3] = {0.02f, -0.01f, 0.0f};
    const float moderate_gyro[3] = {0.17f, -0.01f, 0.0f};
    const float fast_gyro[3] = {0.20f, -0.01f, 0.0f};
    const float accel[3] = {0.0f, 0.0f, -G};
    lean_ekf_t filter = {
        .state = {0.0f, 0.0f, 0.02f, -0.01f},
        .imu_ms = start - 20,
        .initialized = true,
        .gps_valid = true,
        .gps_moving = true,
        .acceleration_valid = true,
    };
    lean_estimate_t estimate;
    filter.gps_ms = start - 10;
    assert(lean_ekf_update(&filter, start - 10, accel, moderate_gyro, &estimate));
    assert(!filter.dynamic_hold_active && estimate.aiding == LEAN_GPS_AIDED);

    for (uint32_t elapsed = 0; elapsed <= 500; elapsed += 10) {
        const uint32_t now = start + elapsed;
        const bool rolling = elapsed == 0 || elapsed == 50;
        filter.gps_ms = now;
        assert(lean_ekf_update(&filter, now, accel, rolling ? fast_gyro : steady_gyro, &estimate));
        if (elapsed < 500) {
            assert(filter.dynamic_hold_active);
            assert(filter.dynamic_hold_until_ms == (elapsed < 50 ? 0u : 50u));
            assert(estimate.aiding == LEAN_GYRO_ONLY);
            assert(filter.state[2] == steady_gyro[0]);
            assert(filter.state[3] == steady_gyro[1]);
        } else {
            assert(!filter.dynamic_hold_active);
            assert(estimate.aiding == LEAN_GPS_AIDED);
            assert(filter.gps_aiding_active && filter.gps_recovery_elapsed_ms == 0);
            assert(filter.gps_recovery_duration_ms == 100);
        }
    }

    assert(lean_ekf_update(&filter, start + 570, accel, steady_gyro, &estimate));
    assert(filter.gps_recovery_elapsed_ms == 70);
    assert(lean_ekf_update(&filter, start + 610, accel, steady_gyro, &estimate));
    assert(filter.gps_recovery_elapsed_ms == 100);

    assert(lean_ekf_update(&filter, start + 620, accel, fast_gyro, &estimate));
    filter.gps_moving = false;
    assert(lean_ekf_update(&filter, start + 630, accel, steady_gyro, &estimate));
    assert(filter.dynamic_hold_active && estimate.aiding == LEAN_GYRO_ONLY);
    assert(!lean_ekf_update(&filter, start + 740, accel, steady_gyro, &estimate));
    assert(!filter.dynamic_hold_active && filter.dynamic_hold_until_ms == 0);
}

static void test_gps_recovery_after_dropout(void) {
    const float gyro[3] = {0.0f, 0.0f, 0.0f};
    const float accel[3] = {0.0f, 0.0f, -G};
    lean_ekf_t filter = {.initialized = true};
    lean_estimate_t estimate;
    for (uint32_t now = 10; now <= 1340; now += 10) {
        if (now % 100 == 0 && (now <= 500 || now >= 900)) {
            lean_ekf_gps(&filter, now, now, 12.0f, 0.0f, true);
        }
        assert(lean_ekf_update(&filter, now, accel, gyro, &estimate));
        if (now == 540) {
            lean_ekf_gps(&filter, now, now, 0.0f, 0.0f, false);
        } else if (now == 550 || now == 900) {
            assert(estimate.aiding == LEAN_GYRO_ONLY);
            assert(!filter.gps_aiding_active && filter.gps_recovery_elapsed_ms == 0);
        } else if (now == 1000 || now == 1170 || now == 1340) {
            assert(estimate.aiding == LEAN_GPS_AIDED);
            assert(filter.gps_aiding_active && filter.gps_recovery_elapsed_ms == now - 1000);
            assert(filter.gps_recovery_duration_ms == 350);
        }
    }
    assert(lean_ekf_update(&filter, 1350, accel, gyro, &estimate));
    assert(filter.gps_recovery_elapsed_ms == 350);
    assert(lean_ekf_update(&filter, 1360, accel, gyro, &estimate));
    assert(filter.gps_recovery_elapsed_ms == 350);
}

static void test_gps_outage_during_hold(void) {
    const float accel[3] = {0.0f, 0.0f, -G};
    const float steady_gyro[3] = {0.0f, 0.0f, 0.0f};
    const float fast_gyro[3] = {0.20f, 0.0f, 0.0f};
    const float settling_gyro[3] = {0.10f, 0.0f, 0.0f};
    lean_ekf_t filter = {.initialized = true, .imu_ms = 90};
    lean_estimate_t estimate;
    lean_ekf_gps(&filter, 0, 0, 12.0f, 0.0f, true);
    lean_ekf_gps(&filter, 100, 100, 12.0f, 0.0f, true);
    assert(lean_ekf_update(&filter, 100, accel, steady_gyro, &estimate));
    assert(estimate.aiding == LEAN_GPS_AIDED);

    assert(lean_ekf_update(&filter, 110, accel, fast_gyro, &estimate));
    assert(filter.dynamic_hold_active && filter.gps_recovery_duration_ms == 100);
    lean_ekf_gps(&filter, 120, 120, 0.0f, 0.0f, false);
    for (uint32_t now = 120; now <= 560; now += 10) {
        if (now % 100 == 0) {
            lean_ekf_gps(&filter, now, now, 12.0f, 0.0f, true);
        }
        assert(lean_ekf_update(&filter, now, accel, now == 120 ? settling_gyro : steady_gyro, &estimate));
        if (now == 120 || now == 130) {
            assert(filter.dynamic_hold_active && estimate.aiding == LEAN_GYRO_ONLY);
        } else if (now == 300) {
            assert(filter.acceleration_valid && filter.dynamic_hold_active &&
                   estimate.aiding == LEAN_GYRO_ONLY);
        }
        assert(filter.gps_recovery_duration_ms == 350);
    }
    assert(estimate.aiding == LEAN_GPS_AIDED && filter.gps_recovery_elapsed_ms == 0);
}

static void test_straight_gravity_without_gps(void) {
    const uint32_t start = UINT32_MAX - 200u;
    const float accel[3] = {0.0f, 0.0f, -G};
    const float zero_gyro[3] = {0.0f};
    const float threshold_gyro[][3] = {{0.03f, 0, 0}, {0, 0.04f, 0}, {0, 0, 0.02f}};
    const float outside_band[3] = {0.0f, 0.0f, -G - 0.23f};
    for (unsigned gate = 0; gate < 4; ++gate) {
        lean_ekf_t filter = {
            .state = {4.0f * RAD_PER_DEG},
            .covariance = {{1.0f}, {0.0f, 1.0f}},
            .imu_ms = start - 10,
            .initialized = true,
            .gps_moving = true,
        };
        lean_estimate_t estimate;
        // A single failing sample immediately before qualification restarts the full window.
        for (uint32_t elapsed = 0; elapsed <= 1000; elapsed += 10) {
            const float *force = elapsed == 500 && gate == 3 ? outside_band : accel;
            const float *rate = elapsed == 500 && gate < 3 ? threshold_gyro[gate] : zero_gyro;
            assert(lean_ekf_update(&filter, start + elapsed, force, rate, &estimate));
            assert(estimate.aiding == LEAN_GYRO_ONLY);
        }
        const float previous_roll = estimate.roll_rad;
        assert(lean_ekf_update(&filter, start + 1010, accel, zero_gyro, &estimate));
        assert(estimate.aiding == LEAN_GRAVITY_AIDED);
        assert(estimate.roll_rad < previous_roll &&
               previous_roll - estimate.roll_rad < 0.1f * RAD_PER_DEG);
        assert(lean_ekf_update(&filter, start + 1020, outside_band, zero_gyro, &estimate));
        assert(estimate.aiding == LEAN_GYRO_ONLY);
    }
}

static void test_gravity_stays_off_in_banked_turn(float roll_deg) {
    const float roll = roll_deg * RAD_PER_DEG;
    // At 180 km/h, a 15 degree bank has low enough yaw for the old gravity gate.
    const float yaw_rate = G * tanf(roll) / 50.0f;
    const float accel[3] = {0, 0, -G / cosf(roll)};
    const float gyro[3] = {0, yaw_rate * sinf(roll), yaw_rate * cosf(roll)};
    lean_ekf_t filter = {.state = {roll}, .initialized = true, .gps_moving = true};
    lean_estimate_t estimate;
    for (uint32_t t = 10; t <= 5000; t += 10) {
        assert(lean_ekf_update(&filter, t, accel, gyro, &estimate));
        assert(estimate.aiding == LEAN_GYRO_ONLY);
        assert(fabsf(estimate.roll_rad - roll) < 0.01f * RAD_PER_DEG);
    }
}

static void test_banked_yaw_at_pitch(void) {
    const float roll = 30.0f * RAD_PER_DEG;
    const float pitch = 20.0f * RAD_PER_DEG;
    const float yaw_rate = 0.7f;
    const float gyro[3] = {
        -yaw_rate * sinf(pitch) + 0.02f,
        yaw_rate * sinf(roll) * cosf(pitch) - 0.01f,
        yaw_rate * cosf(roll) * cosf(pitch),
    };
    float accel[3];
    gravity_sample(roll, pitch, accel);
    lean_ekf_t filter = {
        .state = {roll, pitch, 0.02f, -0.01f},
        .initialized = true,
        .gps_moving = true,
    };
    lean_estimate_t estimate;
    for (uint32_t t = 10; t <= 1000; t += 10) {
        assert(lean_ekf_update(&filter, t, accel, gyro, &estimate));
        assert(!filter.dynamic_hold_active && estimate.aiding == LEAN_GYRO_ONLY);
    }
    assert(fabsf(estimate.roll_rad - roll) < 0.1f * RAD_PER_DEG);
    assert(fabsf(estimate.pitch_rad - pitch) < 0.1f * RAD_PER_DEG);
}

static void test_speed_regression(void) {
    lean_ekf_t f = {0};
    // Seven equal speeds and a 0.12 m/s step give a slope of 0.1 m/s²
    // over eight equally spaced samples. Receive jitter must not affect it.
    for (unsigned i = 0; i < 8; ++i) {
        lean_ekf_gps(&f, 1000 + 100*i + (i%2)*20, (604799600u + 100*i) % 604800000u,
                     0, i == 7 ? 10.12f : 10.0f, true);
    }
#if CONFIG_MT07_EKF_GPS_SPEED_WINDOW == 8
    assert(fabsf(f.forward_m_s2 - 0.1f) < 0.0001f);
    lean_ekf_gps(&f, 1800, 400, 0, 30, true); // Rejected spike.
    assert(f.gps_epoch_ms == 300 && f.speed_count == 8);
    lean_ekf_gps(&f, 1900, 500, 0, 10.0f, true);
    // Actual epoch offsets are [0,1,2,3,4,5,6,8] in tenths of a second.
    assert(fabsf(f.forward_m_s2 - 0.05714286f) < 0.0001f);
#elif CONFIG_MT07_EKF_GPS_SPEED_WINDOW == 2
    assert(fabsf(f.forward_m_s2 - 0.48f) < 0.0001f);
#endif
    lean_ekf_gps(&f, 2000, 600, 0, 0, false);
    assert(!f.acceleration_valid && !f.speed_count);
    lean_ekf_gps(&f, 2100, 700, 8, 0, true);
    lean_ekf_gps(&f, 2200, 800, 7.8f, 0, true);
    assert(fabsf(f.forward_m_s2 + 2.0f) < 0.0001f);
    lean_ekf_gps(&f, 3200, 1800, 6, 0, true);
    assert(!f.acceleration_valid && f.speed_count <= 1);
    lean_ekf_gps(&f, 3300, 1900, 2, 0, true);
    assert(!f.speed_count);
}

static void test_gps_week_boundary(void) {
    lean_ekf_t filter = {0};
    lean_ekf_gps(&filter, 1000, 604799900, 10.0f, 0.0f, true);
    lean_ekf_gps(&filter, 1100, 0, 10.1f, 0.0f, true);
    assert(filter.acceleration_valid);
    assert(fabsf(filter.forward_m_s2 - 1.0f) < 0.001f);
    lean_ekf_gps(&filter, 1120, 0, 11.0f, 0.0f, true);
    assert(filter.gps_ms == 1100);
    lean_ekf_gps(&filter, 1200, 100, 0.0f, 0.0f, false);
    assert(!filter.gps_valid && !filter.acceleration_valid);
    assert(filter.gps_moving); // A missing fix does not imply a stop.
    lean_ekf_gps(&filter, 1300, 200, 0.0f, 0.0f, true);
    assert(!filter.gps_moving);
}

static void test_gps_velocity_spike(void) {
    lean_ekf_t filter = {0};
    lean_ekf_gps(&filter, 1120, 1000, 12.0f, 0.0f, true);
    lean_ekf_gps(&filter, 1220, 1100, 12.1f, 0.0f, true);
    assert(filter.acceleration_valid);
    lean_ekf_gps(&filter, 1320, 1200, 13.3f, 0.0f, true);
    assert(filter.gps_ms == 1220 && filter.gps_epoch_ms == 1100 && filter.acceleration_valid);
    assert(fabsf(filter.forward_m_s2 - 1.0f) < 0.001f);

    lean_ekf_gps(&filter, 1420, 1300, 12.3f, 0.0f, true);
    assert(filter.gps_epoch_ms == 1300 && fabsf(filter.forward_m_s2 - 1.0f) < 0.001f);
    lean_ekf_gps(&filter, 1520, 1400, 11.95f, 0.0f, true);
    lean_ekf_gps(&filter, 1620, 1500, 11.25f, 0.0f, true);
    assert(filter.gps_epoch_ms == 1500 && filter.acceleration_valid);
    assert(fabsf(filter.north_accel_m_s2 + 7.0f) < 0.001f);
}

static void test_gps_launch_speed_gate(void) {
    lean_ekf_t filter = {0};
    lean_ekf_gps(&filter, 1000, 1000, 3.9f, 0.0f, true);
    lean_ekf_gps(&filter, 1100, 1100, 4.0f, 0.0f, true);
    assert(!filter.acceleration_valid);
    lean_ekf_gps(&filter, 1200, 1200, 4.1f, 0.0f, true);
    assert(filter.acceleration_valid);
    assert(fabsf(filter.forward_m_s2 - 1.0f) < 0.001f);
    lean_ekf_gps(&filter, 1300, 1300, 3.9f, 0.0f, true);
    assert(!filter.acceleration_valid && !filter.gps_aiding_active);
    assert(filter.gps_valid && filter.gps_moving && filter.gps_ms == 1300);
}

static void test_accelerometer_vibration_and_impulse(void) {
    const float gyro[3] = {0.0f};
    const float gravity[3] = {0.0f, 0.0f, -G};
    const float bump[3] = {0.0f, 0.0f, -3.5f * G};
    lean_ekf_t filter = {.initialized = true, .covariance = {{0.04f}, {0.0f, 0.04f}}};
    lean_estimate_t estimate;
    assert(lean_ekf_update(&filter, 10, gravity, gyro, &estimate));
    assert(lean_ekf_update(&filter, 20, bump, gyro, &estimate));
    assert(estimate.aiding == LEAN_GYRO_ONLY);
    assert(filter.accel_average[2] == -G);

    const float vibration[3] = {0.0f, 2.0f, -sqrtf(G * G - 4.0f)};
    assert(lean_ekf_update(&filter, 30, vibration, gyro, &estimate));
    assert(estimate.aiding == LEAN_GYRO_ONLY);
    assert(fabsf(estimate.roll_rad) < 2.0f * RAD_PER_DEG);
}

static void test_pitch_during_longitudinal_step(float step_m_s2, uint32_t gps_latency_ms) {
    const uint32_t step_ms = 2500;
    lean_ekf_t filter = {.initialized = true, .gps_moving = true};
    lean_estimate_t estimate;
    float pitch = 0.0f;
    for (uint32_t t = 10; t <= step_ms + 2000; t += 10) {
        if (t >= gps_latency_ms && (t - gps_latency_ms) % 100 == 0) {
            const uint32_t epoch = t - gps_latency_ms;
            const float elapsed_s = epoch > step_ms ? (epoch - step_ms) * 0.001f : 0.0f;
            lean_ekf_gps(&filter, t, epoch, 22.0f + step_m_s2 * elapsed_s, 0.0f, true);
        }
        const float forward = t > step_ms ? step_m_s2 : 0.0f;
        const float pitch_rate = (0.75f * RAD_PER_DEG * forward - pitch) / 0.26f;
        pitch += 0.01f * pitch_rate;
        const float accel[3] = {
            cosf(pitch) * forward + G * sinf(pitch),
            0.0f,
            sinf(pitch) * forward - G * cosf(pitch),
        };
        const float gyro[3] = {0.0f, pitch_rate, 0.0f};
        assert(lean_ekf_update(&filter, t, accel, gyro, &estimate));
        if (t > step_ms && t <= step_ms + 300) {
            assert(fabsf(estimate.pitch_rad - pitch) < 0.4f * RAD_PER_DEG);
        }
    }
    assert(estimate.aiding == LEAN_GPS_AIDED);
    assert(fabsf(estimate.pitch_rad - pitch) < 0.75f * RAD_PER_DEG);
    assert(fabsf(filter.longitudinal_residual_m_s2) < 0.8f);
}

static lean_wheelie_t wheelie_sample(lean_ekf_t *filter, uint32_t now, float speed,
                                    float pitch_deg, float roll_deg, float gyro_y) {
    filter->gps_ms = now;
    filter->speed_m_s = speed;
    filter->state[0] = roll_deg * RAD_PER_DEG;
    filter->state[1] = pitch_deg * RAD_PER_DEG;
    const float accel[3] = {0, 0, -3.0f * G};
    const float gyro[3] = {0, gyro_y, 0};
    lean_estimate_t estimate;
    assert(lean_ekf_update(filter, now, accel, gyro, &estimate));
    return estimate.wheelie;
}

static void test_wheelie_hysteresis(void) {
    lean_ekf_t filter = {.initialized = true, .gps_valid = true, .road_pitch_baseline_deg = 10.0f};
    uint32_t now = 10;
    assert(!wheelie_sample(&filter, now, 4.2f, 27, 0, 0.3f).wheelie_active);
    now += 10;
    assert(!wheelie_sample(&filter, now, 12, 27, 20, 0.3f).wheelie_active);
    for (unsigned i = 0; i < 26; ++i) {
        now += 10;
        assert(!wheelie_sample(&filter, now, 12, 10, 0, 0).wheelie_active);
    }
    now += 10;
    assert(!wheelie_sample(&filter, now, 12, 27, 0, 0).wheelie_active);
    now += 10;
    assert(wheelie_sample(&filter, now, 12, 27, 0, 0.3f).wheelie_active);
    for (unsigned i = 0; i < 30; ++i) {
        now += 10;
        assert(wheelie_sample(&filter, now, 12, 18, 0, 0).wheelie_active);
    }
    for (unsigned i = 0; i < 7; ++i) {
        now += 10;
        assert(wheelie_sample(&filter, now, 12, 10, 0, 0).wheelie_active);
    }
    now += 10;
    const lean_wheelie_t event = wheelie_sample(&filter, now, 12, 10, 0, 0);
    assert(!event.wheelie_active && event.wheelie_count == 1);
    assert(event.wheelie_duration_ms == 300 && fabsf(event.wheelie_distance_m - 3.6f) < 0.001f);
    assert(event.wheelie_peak_pitch_deg > 17.0f);

    now += 10;
    assert(wheelie_sample(&filter, now, 12, 32, 0, 0.3f).wheelie_active);
    lean_wheelie_t after_hop = {0};
    for (unsigned i = 0; i < 8; ++i) {
        now += 10;
        after_hop = wheelie_sample(&filter, now, 2.5f, 32, 0, 0);
    }
    assert(!after_hop.wheelie_active && after_hop.wheelie_count == 1);
    assert(after_hop.wheelie_peak_pitch_deg == event.wheelie_peak_pitch_deg);
    assert(after_hop.wheelie_duration_ms == event.wheelie_duration_ms);
}

static void test_wheelie_downweights_acceleration(void) {
    const float pitch = 18.0f * RAD_PER_DEG;
    float accel[3];
    gravity_sample(4.0f * RAD_PER_DEG, pitch, accel);
    const float gyro[3] = {0};
    lean_ekf_t grounded = {
        .state = {0, pitch}, .covariance = {{0.04f}, {0, 0.04f}},
        .initialized = true, .gps_valid = true, .gps_moving = true, .acceleration_valid = true,
        .speed_m_s = 12.0f, .gps_aiding_active = true,
        .gps_recovery_duration_ms = 350, .gps_recovery_elapsed_ms = 350,
    };
    lean_ekf_t airborne = grounded;
    airborne.wheelie.wheelie_active = true;
    lean_estimate_t normal, protected;
    assert(lean_ekf_update(&grounded, 10, accel, gyro, &normal));
    assert(lean_ekf_update(&airborne, 10, accel, gyro, &protected));
    assert(normal.aiding == LEAN_GPS_AIDED && protected.aiding == LEAN_GPS_AIDED);
    assert(protected.wheelie.wheelie_active);
    assert(fabsf(protected.roll_rad) < 0.1f * fabsf(normal.roll_rad));
}

static void test_rolling_accel_pair(void) {
    lean_ekf_t f = {0};
    lean_estimate_t e;
    const float gyro[] = {0, 0, 0};
    float accel[] = {0, 0, -G};
    for (unsigned t = 0; t <= 2500; t += 5)
        lean_ekf_update(&f, t, accel, gyro, &e);

    // Every correction sees +0.5 m/s^2 without the two-tap filter.
    // Vary spacing between 3 and 7 ms while keeping the correction phase fixed.
    for (unsigned t = 2510; t <= 4500; t += 10) {
        accel[1] = -0.5f;
        assert(lean_ekf_update(&f, t - (3 + (t / 10) % 5), accel, gyro, &e));
        accel[1] = 0.5f;
        assert(lean_ekf_update(&f, t, accel, gyro, &e));
        assert(e.aiding == LEAN_GRAVITY_AIDED);
        assert(fabsf(e.roll_rad) < 1e-6f);
    }

    // A missed tick must not carry the previous +0.5 into a 10 ms update.
    accel[1] = 0;
    assert(lean_ekf_update(&f, 4510, accel, gyro, &e));
    assert(fabsf(e.roll_rad) < 1e-6f);
    const float shock[] = {0, 10, -35};
    assert(lean_ekf_update(&f, 4515, shock, gyro, &e));
    assert(!f.previous_accel_valid);
    assert(lean_ekf_update(&f, 4520, accel, gyro, &e));
    assert(fabsf(e.roll_rad) < 1e-6f);
    lean_ekf_reset_attitude(&f);
    assert(!f.previous_accel_valid);
}

static void test_multirate(void) {
    lean_ekf_t filter = {0};
    lean_estimate_t e;
    float accel[] = {0, 0, -G};
    float gyro[] = {0, 0, 0};
    for (uint32_t t = 0; t <= 2500; t += 5)
        lean_ekf_update(&filter, t, accel, gyro, &e);
    assert(e.aiding == LEAN_GRAVITY_AIDED);
    assert(filter.correction_phase_ms == 0);
    gravity_sample(0.1f, 0, accel);
    gyro[0] = 0.01f;
    assert(lean_ekf_update(&filter, 2505, accel, gyro, &e));
    assert(fabsf(e.roll_rad - 0.00005f) < 1e-6f);
    assert(e.aiding == LEAN_GRAVITY_AIDED);
    assert(lean_ekf_update(&filter, 2510, accel, gyro, &e));
    assert(e.roll_rad > 0.0001f);
    assert(lean_ekf_update(&filter, 2515, accel, gyro, &e));
    assert(filter.correction_phase_ms == 5);
    assert(!lean_ekf_update(&filter, 2700, accel, gyro, &e));
    assert(filter.correction_phase_ms == 0);
}

int main(void) {
    test_rolling_accel_pair();
    test_multirate();
    test_static_and_gap();
    test_stationary_z_bias();
    test_supported_turn(0.5f);
    test_supported_turn(-0.5f);
    test_dynamic_hold();
    test_gps_recovery_after_dropout();
    test_gps_outage_during_hold();
    test_straight_gravity_without_gps();
    test_gravity_stays_off_in_banked_turn(15.0f);
    test_gravity_stays_off_in_banked_turn(35.0f);
    test_banked_yaw_at_pitch();
    test_speed_regression();
    test_gps_week_boundary();
    test_gps_velocity_spike();
    test_gps_launch_speed_gate();
    test_accelerometer_vibration_and_impulse();
    test_pitch_during_longitudinal_step(5.0f, 120);
    test_pitch_during_longitudinal_step(-7.0f, 120);
    test_pitch_during_longitudinal_step(5.0f, 250);
    test_pitch_during_longitudinal_step(-7.0f, 250);
    test_wheelie_hysteresis();
    test_wheelie_downweights_acceleration();
    puts("Lean EKF checks passed");
    return 0;
}
