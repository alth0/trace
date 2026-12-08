#pragma once

#include "lean_imu_frame.h"

/* Transform heading-frame specific force into the bike's FRD body frame. */
static inline void sim_body_specific_force(float roll, float pitch, float forward,
                                           float right, float upward, float accel[3]) {
    const float down = -LEAN_GRAVITY_M_S2 - upward;
    const float tilted_down = sinf(pitch) * forward + cosf(pitch) * down;
    accel[0] = cosf(pitch) * forward - sinf(pitch) * down;
    accel[1] = cosf(roll) * right + sinf(roll) * tilted_down;
    accel[2] = -sinf(roll) * right + cosf(roll) * tilted_down;
}

static inline int16_t sim_quantize_imu(float value, float scale) {
    return (int16_t)lroundf(fminf(INT16_MAX, fmaxf(INT16_MIN, value / scale)));
}

enum { SIM_WHEELIE_DURATION_MS = 1800 };

/* Scripted lift, hold and landing used by both host simulators. */
static inline float sim_wheelie_lift_deg(uint32_t elapsed_ms) {
    const float lift = fminf(1.0f, elapsed_ms / 320.0f);
    const float landing = fminf(1.0f, fmaxf(0.0f, (SIM_WHEELIE_DURATION_MS - (float)elapsed_ms) / 400.0f));
    const float phase = fminf(lift, landing);
    return 24.0f * phase * phase * (3.0f - 2.0f * phase);
}
