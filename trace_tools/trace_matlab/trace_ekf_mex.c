#include "mex.h"
#include "trace_batch.h"

static const double *matrix(const mxArray *x, size_t cols) {
    if (!mxIsDouble(x) || mxIsComplex(x) || mxIsSparse(x) ||
        mxGetNumberOfDimensions(x) != 2 || mxGetN(x) != cols)
        mexErrMsgIdAndTxt("TRACE:shape", "Expected full real double IMU Nx7 and GNSS Mx5.");
    const double *p = mxGetDoubles(x);
    size_t n = mxGetM(x);
    for (size_t i = 0; i < mxGetNumberOfElements(x); ++i) {
        double v = p[i];
        if (!isfinite(v) || fabs(v) > 4294967295.0)
            mexErrMsgIdAndTxt("TRACE:range", "Invalid sensor value or timestamp.");
        if (i < n && (v < 0 || floor(v) != v || (i && v <= p[i-1])))
            mexErrMsgIdAndTxt("TRACE:time", "Use strictly increasing uint32 millisecond times.");
        if (cols == 5 && i >= n && i < 2*n && (v < 0 || v >= 604800000 || floor(v) != v))
            mexErrMsgIdAndTxt("TRACE:epoch", "Expected GNSS time of week in milliseconds.");
        if (cols == 5 && i >= 4*n && v != 0 && v != 1)
            mexErrMsgIdAndTxt("TRACE:fix", "Fix validity must be zero or one.");
    }
    return p;
}

void mexFunction(int nlhs, mxArray *plhs[], int nrhs, const mxArray *prhs[]) {
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
    if (nlhs != 1 || nrhs != 3 || !mxIsDouble(prhs[2]) || mxIsSparse(prhs[2]) ||
        mxIsComplex(prhs[2]) || mxGetNumberOfDimensions(prhs[2]) != 2 ||
        mxGetM(prhs[2]) != mxGetM(prhs[0]) || mxGetN(prhs[2]) != 2)
        mexErrMsgIdAndTxt("TRACE:usage", "Use y = trace_fused_mex(imu, gps, [front rear]).");
#else
    if (nlhs != 1 || nrhs != 2)
        mexErrMsgIdAndTxt("TRACE:usage", "Use y = trace_ekf_mex(imu, gps).");
#endif
    const double *imu = matrix(prhs[0], 7);
    const double *gps = matrix(prhs[1], 5);
    size_t n = mxGetM(prhs[0]);
    plhs[0] = mxCreateDoubleMatrix(n, TRACE_COLUMNS, mxREAL);
    trace_batch(imu, n, gps, mxGetM(prhs[1]),
#ifdef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
                mxGetDoubles(prhs[2]),
#endif
                mxGetDoubles(plhs[0]));
}
