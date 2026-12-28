#include <assert.h>
#include <math.h>
#include "virtual_brake.h"

int main(void) {
    virtual_brake_t brake = {0};
    for (unsigned i = 0; i < 1000; ++i) {
        const float grade = atanf(0.10f);
        const float measured_x = 9.80665f * sinf(grade);
        assert(!virtual_brake_update(&brake, i * 10, true,
            virtual_brake_net_accel(measured_x, grade), 0.0f));
    }
    const float steep = atanf(-0.45f);
    assert(!virtual_brake_update(&brake, 10000, true,
        virtual_brake_net_accel(9.80665f * sinf(steep), steep), 0.0f));
    assert(virtual_brake_update(&brake, 10100, true, -3.1f, 4.0f));
    assert(virtual_brake_update(&brake, 10150, true, -1.0f, 7.0f));
    assert(virtual_brake_update(&brake, 10200, true, -2.5f, 5.5f));
    assert(!virtual_brake_update(&brake, 10210, true, -2.0f, 5.5f));
    assert(!virtual_brake_update(&brake, 10220, true, -3.1f, 5.0f));
    assert(virtual_brake_update(&brake, UINT32_MAX-40u, true, -4.0f, 0.0f));
    assert(virtual_brake_update(&brake, 40, true, 0.0f, 0.0f));
    assert(!virtual_brake_update(&brake, 60, true, 0.0f, 0.0f));
    return 0;
}
