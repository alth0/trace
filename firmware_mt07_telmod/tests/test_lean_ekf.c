#include "lean_ekf.h"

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
    const float gyro[3] = {0.01f, -0.02f, 0.0f};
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

static void test_supported_turn(float yaw_rate) {
    lean_ekf_t filter = {0};
    lean_estimate_t estimate;
    const float initial_accel[3] = {0.0f, 0.0f, -G};
    const float bias[3] = {0.011f, -0.008f, 0.0f};
    for (uint32_t t = 0; t < 1000; t += 10) {
        lean_ekf_update(&filter, t, initial_accel, bias, &estimate);
    }
    assert(filter.initialized);

    const float speed = 12.0f;
    const float lateral = speed * yaw_rate;
    const float roll = atanf(lateral / G);
    const float accel[3] = {0.0f, 0.0f, -hypotf(lateral, G)};
    const float gyro[3] = {bias[0], bias[1] + yaw_rate * sinf(roll), yaw_rate * cosf(roll)};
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
    const uint32_t start = UINT32_MAX - 649u;
    const float steady_gyro[3] = {0.02f, -0.01f, 0.0f};
    const float fast_gyro[3] = {0.72f, -0.01f, 0.0f};
    const float accel[3] = {0.0f, 0.0f, -G};
    lean_ekf_t filter = {
        .state = {0.0f, 0.0f, 0.02f, -0.01f},
        .imu_ms = start - 10,
        .initialized = true,
        .gps_valid = true,
        .gps_moving = true,
        .acceleration_valid = true,
    };
    lean_estimate_t estimate;

    for (uint32_t elapsed = 0; elapsed <= 700; elapsed += 10) {
        const uint32_t now = start + elapsed;
        const bool rolling = elapsed == 0 || elapsed == 50;
        filter.gps_ms = now;
        assert(lean_ekf_update(&filter, now, accel, rolling ? fast_gyro : steady_gyro, &estimate));
        if (elapsed < 700) {
            assert(filter.dynamic_hold_active);
            assert(filter.dynamic_hold_until_ms == (elapsed < 50 ? 0u : 50u));
            assert(estimate.aiding == LEAN_GYRO_ONLY);
            assert(filter.state[2] == steady_gyro[0]);
            assert(filter.state[3] == steady_gyro[1]);
        } else {
            assert(!filter.dynamic_hold_active);
            assert(estimate.aiding == LEAN_GPS_AIDED);
        }
    }

    assert(lean_ekf_update(&filter, start + 710, accel, fast_gyro, &estimate));
    filter.gps_moving = false;
    assert(lean_ekf_update(&filter, start + 720, accel, steady_gyro, &estimate));
    assert(filter.dynamic_hold_active && estimate.aiding == LEAN_GRAVITY_AIDED);
    assert(!lean_ekf_update(&filter, start + 830, accel, steady_gyro, &estimate));
    assert(!filter.dynamic_hold_active && filter.dynamic_hold_until_ms == 0);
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

int main(void) {
    test_static_and_gap();
    test_supported_turn(0.5f);
    test_supported_turn(-0.5f);
    test_dynamic_hold();
    test_banked_yaw_at_pitch();
    test_gps_week_boundary();
    puts("Lean EKF checks passed");
    return 0;
}
