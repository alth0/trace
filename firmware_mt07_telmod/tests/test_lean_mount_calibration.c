#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "lean_mount_calibration.h"

#include <assert.h>
#include <stdio.h>

static const int16_t tilted_accel[3] = {286, -428, -8176};
static const int16_t steady_gyro[3] = {20, -14, 0};

static void check_quiet_window(void) {
    lean_mount_calibration_t calibration = {0};
    float offsets[2];
    const uint32_t start = UINT32_MAX - 1000u;
    lean_mount_calibration_start(&calibration, start);
    for (uint32_t elapsed = 0; elapsed < 2250; elapsed += 10) {
        assert(lean_mount_calibration_sample(&calibration, start + elapsed, tilted_accel,
                                             steady_gyro, false, offsets) == LEAN_MOUNT_WAITING);
    }
    assert(lean_mount_calibration_sample(&calibration, start + 2250, tilted_accel,
                                         steady_gyro, false, offsets) == LEAN_MOUNT_READY);
    assert(!calibration.active);
    assert(fabsf(offsets[0] - 3.0f) < 0.02f);
    assert(fabsf(offsets[1] - 2.0f) < 0.02f);

    float mount[3][3], accel[3], gyro[3];
    lean_mount_rotation(mount, offsets[0], offsets[1], 42.0f);
    lean_imu_to_body(mount, tilted_accel, steady_gyro, accel, gyro);
    assert(hypotf(accel[0], accel[1]) < 0.001f);
    assert(accel[2] < -9.8f);

    lean_ekf_t filter = {.initialized = true, .gps_valid = true, .gps_ms = 80};
    lean_ekf_reset_attitude(&filter);
    assert(!filter.initialized && filter.gps_valid && filter.gps_ms == 80);
    lean_estimate_t estimate;
    for (uint32_t t = 10; t <= 500; t += 10) {
        lean_ekf_update(&filter, t, accel, gyro, &estimate);
    }
    assert(filter.initialized && estimate.aiding == LEAN_GRAVITY_AIDED);
    assert(fabsf(estimate.roll_rad) < 0.001f && fabsf(estimate.pitch_rad) < 0.001f);
}

static void check_interrupted_window(void) {
    lean_mount_calibration_t calibration = {0};
    float offsets[2];
    const int16_t rotated_accel[3] = {286, 0, -8176};
    const int16_t moving_gyro[3] = {200, 0, 0};

    lean_mount_calibration_start(&calibration, 0);
    assert(lean_mount_calibration_sample(&calibration, 250, tilted_accel, steady_gyro, true,
                                         offsets) == LEAN_MOUNT_REJECTED);
    lean_mount_calibration_start(&calibration, 0);
    assert(lean_mount_calibration_sample(&calibration, 250, tilted_accel, moving_gyro, false,
                                         offsets) == LEAN_MOUNT_REJECTED);
    lean_mount_calibration_start(&calibration, 0);
    assert(lean_mount_calibration_sample(&calibration, 250, tilted_accel, steady_gyro, false,
                                         offsets) == LEAN_MOUNT_WAITING);
    assert(lean_mount_calibration_sample(&calibration, 260, rotated_accel, steady_gyro, false,
                                         offsets) == LEAN_MOUNT_REJECTED);
    lean_mount_calibration_start(&calibration, 0);
    assert(lean_mount_calibration_sample(&calibration, 250, tilted_accel, steady_gyro, false,
                                         offsets) == LEAN_MOUNT_WAITING);
    assert(lean_mount_calibration_sample(&calibration, 351, tilted_accel, steady_gyro, false,
                                         offsets) == LEAN_MOUNT_REJECTED);
    assert(!calibration.active);
}

int main(void) {
    check_quiet_window();
    check_interrupted_window();
    puts("Mounting calibration checks passed");
    return 0;
}
