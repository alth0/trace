#include "vehicle_velocity.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
    const velocity_noise_t *n = &velocity_default_noise;
    vehicle_velocity_t v = {0};
    uint32_t start = UINT32_MAX - 700;
    for (unsigned t = 0; t <= 3000; t += 5) {
        uint32_t now = start + t;
        velocity_predict(&v, n, now);
        float speed = 30 - 0.006f * t;
        if (!(t % 50)) assert(velocity_observe(&v, n, now, VV_REAR, speed));
        if (!(t % 100)) assert(velocity_observe(&v, n, now, VV_FRONT, speed));
        if (!(t % 100) && t < 1000) assert(velocity_observe(&v, n, now, VV_GNSS, speed));
        assert(v.valid && !v.disagreement && v.pvv * v.paa >= v.pva * v.pva);
    }
    assert(v.active == 3 && fabsf(v.acceleration + 6) < 0.01f);
    assert(fabsf(v.speed - 12) < 0.01f);
    uint32_t t = start + 3000;
    assert(!velocity_observe(&v, n, t, VV_FRONT, 22)); // duplicate
    assert(!velocity_observe(&v, n, t-1, VV_FRONT, 22));
    assert(!velocity_observe(&v, n, t+5, VV_FRONT, NAN));
    assert(!velocity_observe(&v, n, t+50, VV_REAR, 25));
    assert(v.disagreement && v.rejected == 1);
    assert(velocity_observe(&v, n, t+100, VV_GNSS, 11.4f));
    velocity_predict(&v, n, t+350);
    assert(v.active == 4 && !v.disagreement);
    velocity_predict(&v, n, t+405);
    assert(!v.valid && !v.active);
    assert(velocity_observe(&v, n, t+500, VV_GNSS, 0));
    assert(v.valid && v.speed == 0 && v.acceleration == 0);
    puts("Velocity shadow checks passed");
}
