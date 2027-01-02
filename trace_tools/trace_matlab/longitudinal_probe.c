/* Test-only observer for Core's default GNSS-aided EKF. Same input columns
 * as trace_ekf_mex.c. No candidate feeds back into the production filter. */
#include "mex.h"
#include "sdkconfig.h"
#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "virtual_brake.h"

static const double *input(const mxArray *x, size_t width) {
    if (!mxIsDouble(x) || mxIsComplex(x) || mxIsSparse(x) ||
        mxGetNumberOfDimensions(x) != 2 || mxGetN(x) != width)
        mexErrMsgIdAndTxt("TRACE:shape", "Expected double IMU Nx7 and GNSS Mx5.");
    const double *v = mxGetDoubles(x);
    size_t n = mxGetM(x);
    for (size_t i = 0; i < n*width; ++i) {
        if (!isfinite(v[i]) || fabs(v[i]) > UINT32_MAX ||
            (i < n && (v[i] < 0 || floor(v[i]) != v[i] || (i && v[i] <= v[i-1]))) ||
            (width == 5 && i >= n && i < n*2 && (v[i] < 0 || v[i] >= 604800000)))
            mexErrMsgIdAndTxt("TRACE:input", "Invalid sensor data or timestamp.");
    }
    return v;
}

void mexFunction(int nlhs, mxArray *out[], int nrhs, const mxArray *in[]) {
    if (nlhs != 1 || nrhs != 2)
        mexErrMsgIdAndTxt("TRACE:usage", "Use y = longitudinal_probe(imu, gps)");
    const double *imu = input(in[0],7), *gps = input(in[1],5);
    const size_t n = mxGetM(in[0]), m = mxGetM(in[1]);
    out[0] = mxCreateDoubleMatrix(n, 6, mxREAL);
    double *v = mxGetDoubles(out[0]);
    size_t j = 0;
    lean_ekf_t f = {0};
    for (size_t i = 0; i < n; ++i) {
        uint32_t now = (uint32_t)imu[i];
        while (j < m && gps[j] <= now) {
            lean_ekf_gps(&f, (uint32_t)gps[j], (uint32_t)gps[j+m],
                (float)gps[j+2*m], (float)gps[j+3*m], gps[j+4*m] != 0);
            ++j;
        }
        float a[3], w[3];
        for (size_t k=0; k<3; ++k) {
            a[k] = (float)imu[i+(k+1)*n];
            w[k] = (float)imu[i+(k+4)*n];
        }
        lean_estimate_t e;
        bool ok = lean_ekf_update(&f,now,a,w,&e);
        v[i] = ok ? e.roll_rad : NAN;
        v[i+n] = ok ? e.pitch_rad : NAN;
        v[i+2*n] = ok && f.accel_average_valid ?
            virtual_brake_net_accel(f.accel_average[0], f.road_pitch_baseline_deg*LEAN_DEG_TO_RAD) : NAN;
        bool fresh = f.gps_valid && (now-f.gps_ms) <= CONFIG_MT07_GPS_DROPOUT_TIMEOUT_MS;
        v[i+3*n] = fresh && f.acceleration_valid ? f.forward_m_s2 : NAN;
        v[i+4*n] = ok ? (a[0]-LEAN_GRAVITY_M_S2*sinf(e.pitch_rad))/cosf(e.pitch_rad) : NAN;
        /* Inverting both rotations also cancels vertical specific force. */
        v[i+5*n] = ok ? cosf(e.pitch_rad)*a[0] + sinf(e.pitch_rad)*
            (sinf(e.roll_rad)*a[1]+cosf(e.roll_rad)*a[2]) : NAN;
    }
}
