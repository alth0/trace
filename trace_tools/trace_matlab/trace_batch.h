#pragma once
#include "lean_ekf.h"
#include <stddef.h>
#include <math.h>

enum { TRACE_COLUMNS = 30 };

// MATLAB column-major matrices. Each call starts a separate ride.
static void trace_batch(const double *imu, size_t n, const double *gps, size_t m,
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
                        const double *wheels,
#endif
                        double *out) {
    lean_ekf_t f = {0};
    size_t j = 0;
    for (size_t i = 0; i < n; ++i) {
        while (j < m && gps[j] <= imu[i]) {
            lean_ekf_gps(&f, (uint32_t)gps[j], (uint32_t)gps[j+m],
                         (float)gps[j+2*m], (float)gps[j+3*m], gps[j+4*m] != 0);
            ++j;
        }
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
        for (unsigned k = 0; k < 2; ++k)
            if (isfinite(wheels[i+k*n])) lean_ekf_wheel(&f, k, (float)wheels[i+k*n]);
#endif
        float a[3], w[3];
        for (unsigned k = 0; k < 3; ++k) {
            a[k] = (float)imu[i+(1+k)*n];
            w[k] = (float)imu[i+(4+k)*n];
        }
        lean_estimate_t e;
        bool valid = lean_ekf_update(&f, (uint32_t)imu[i], a, w, &e);
        const double row[] = {
            valid ? e.roll_rad : NAN, valid ? e.pitch_rad : NAN,
            valid ? f.state[2] : NAN, valid ? f.state[3] : NAN,
            valid ? e.aiding : 0, f.wheelie.wheelie_active, f.wheelie.wheelie_count,
            f.road_pitch_baseline_deg, f.acceleration_valid ? f.forward_m_s2 : NAN,
            f.dynamic_hold_active, f.gps_recovery_elapsed_ms, f.gps_recovery_duration_ms,
            f.longitudinal_residual_m_s2, f.gps_valid
        };
        for (size_t k = 0; k < sizeof(row)/sizeof(*row); ++k) out[i+k*n] = row[k];
        for (unsigned k = 0; k < 16; ++k)
            out[i+(14+k)*n] = valid ? f.covariance[k%4][k/4] : NAN;
    }
}
