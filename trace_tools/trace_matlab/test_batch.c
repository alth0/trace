// Native test of MATLAB column ordering and event interleaving without MATLAB.
#include "trace_batch.h"
#include <assert.h>
#include <stdio.h>

enum { N = 3601, M = 361 };
static double imu[7*N], gps[5*M], output[TRACE_COLUMNS*N];

int main(void) {
    lean_ekf_t f = {0};
    for (unsigned j = 0; j < M; ++j) {
        gps[j] = 100*j + 80;
        gps[M+j] = 100*j;
        gps[2*M+j] = fmin(15, fmax(0, (double)j-20)*0.3);
        gps[4*M+j] = j < 140 || j >= 200;
    }
    for (unsigned i = 0; i < N; ++i) {
        imu[i] = i*10;
        imu[3*N+i] = -9.80665;
        imu[4*N+i] = 0.01;
        imu[5*N+i] = -0.005;
        imu[6*N+i] = i > 1000 ? 0.1 : 0;
    }
    trace_batch(imu,N,gps,M,output);
    assert(isnan(output[0]) && output[4*N+1000] == LEAN_GPS_AIDED);
    assert(output[4*N+1600] != LEAN_GPS_AIDED);
    for (unsigned i = 0; i < N; ++i) {
        if (i%10 == 8) {
            unsigned j = i/10;
            lean_ekf_gps(&f, i*10, j*100, (float)gps[2*M+j], 0, gps[4*M+j] != 0);
        }
        float a[] = {0,0,-9.80665f}, w[] = {0.01f,-0.005f,i>1000 ? 0.1f : 0};
        lean_estimate_t e;
        bool valid = lean_ekf_update(&f,i*10,a,w,&e);
        assert(output[4*N+i] == (valid ? e.aiding : 0));
        if (!valid) continue;
        assert(output[i] == e.roll_rad && output[N+i] == e.pitch_rad);
        assert(output[2*N+i] == f.state[2] && output[3*N+i] == f.state[3]);
        for (unsigned k = 0; k < 16; ++k)
            assert(output[(14+k)*N+i] == f.covariance[k%4][k/4]);
    }
    trace_batch(imu,N,NULL,0,output);
    for (unsigned i = 0; i < N; ++i) assert(output[4*N+i] != LEAN_GPS_AIDED);
    puts("TRACE batch parity passed (3601 samples, delayed GPS, outage and no GPS).");
}
