#include "lean_ekf.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

#ifndef CONFIG_MT07_EKF_CAN_VELOCITY_AIDING
#error "Compile the test and lean_ekf.c with CONFIG_MT07_EKF_CAN_VELOCITY_AIDING=1"
#endif

static lean_estimate_t step(lean_ekf_t *f, uint32_t t) {
    const float a[] = {0, 0, -9.80665f}, w[] = {0, 0, 0};
    lean_estimate_t estimate = {0};
    lean_ekf_update(f, t, a, w, &estimate);
    return estimate;
}

int main(void) {
    lean_ekf_t f = {0};
    for (unsigned t = 0; t < 1000; t += 5) step(&f,t);
    assert(f.initialized);
    for (unsigned t = 1000; t < 2000; t += 5) {
        if (t % 100 == 0) lean_ekf_wheel(&f, VV_FRONT, 15);
        if (t % 50 == 0) lean_ekf_wheel(&f, VV_REAR, 15);
        step(&f,t);
    }
    assert(f.velocity.active == 3 && f.acceleration_valid);
    assert(step(&f,2000).aiding == LEAN_GPS_AIDED);
    lean_ekf_wheel(&f, VV_REAR, 30);
    step(&f,2005);
    assert(f.velocity.disagreement && !f.acceleration_valid);
    assert(f.velocity.rejected == 1 && fabsf(f.speed_m_s - 15) < 0.001f);
    lean_ekf_gps(&f,2010,100,15,0,true);
    step(&f,2010);
    assert(f.acceleration_valid);
    lean_ekf_gps(&f,2015,100,25,0,true);
    step(&f,2015);
    assert(f.velocity.accepted_ms[VV_GNSS] == 2010);
    f.wheelie.wheelie_active = true;
    lean_ekf_wheel(&f, VV_FRONT, 0);
    step(&f,2020);
    assert(!(f.velocity.active & 1) && !(f.velocity.seen & 1));
    for (unsigned t = 2025; t <= 2300; t += 5) step(&f,t);
    assert(f.velocity.active == 4);
    lean_ekf_gps(&f,2305,200,0,0,false);
    step(&f,2305);
    assert(!f.acceleration_valid && !f.velocity.active);
    lean_ekf_wheel(&f,VV_FRONT,10);
    step(&f,2310);
    assert(!f.acceleration_valid); // single observation cannot establish acceleration
    for (unsigned t = 2315; t <= 2700; t += 5) step(&f,t);
    assert(!f.velocity.active && !f.acceleration_valid);
    puts("Integrated velocity aiding checks passed");
}
