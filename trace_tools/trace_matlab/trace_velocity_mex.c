#include "mex.h"
#include "vehicle_velocity.h"
#include <math.h>

// One row per tick. Missing observations must be NaN, never held samples.
void mexFunction(int nlhs, mxArray *out[], int nrhs, const mxArray *in[]) {
    if (nlhs != 1 || nrhs != 1 || !mxIsDouble(in[0]) || mxIsSparse(in[0]) ||
        mxIsComplex(in[0]) || mxGetNumberOfDimensions(in[0]) != 2 || mxGetN(in[0]) != 4)
        mexErrMsgIdAndTxt("TRACE:shape", "Use y = trace_velocity_mex([ms front rear gps]).");
    size_t n = mxGetM(in[0]);
    const double *x = mxGetDoubles(in[0]);
    out[0] = mxCreateDoubleMatrix(n, 5, mxREAL);
    double *y = mxGetDoubles(out[0]);
    vehicle_velocity_t v = {0};
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(x[i]) || x[i] < 0 || x[i] > UINT32_MAX || floor(x[i]) != x[i] ||
            (i && x[i] <= x[i-1]))
            mexErrMsgIdAndTxt("TRACE:time", "Use increasing uint32 millisecond timestamps.");
        uint32_t t = (uint32_t)x[i];
        velocity_predict(&v, &velocity_default_noise, t);
        for (unsigned j = 0; j < VV_SOURCES; ++j) {
            double z = x[i+n*(j+1)];
            if (!isnan(z)) velocity_observe(&v, &velocity_default_noise, t, j, (float)z);
        }
        y[i] = v.valid ? v.speed : NAN;
        y[i+n] = v.valid ? v.acceleration : NAN;
        y[i+2*n] = v.active;
        y[i+3*n] = v.disagreement;
        y[i+4*n] = v.rejected;
    }
}
