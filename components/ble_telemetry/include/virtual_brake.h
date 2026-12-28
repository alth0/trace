#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

/** Virtual brake thresholds, in m/s², percent and milliseconds. */
#define VIRTUAL_BRAKE_ENGAGE_M_S2 (-3.0f)
#define VIRTUAL_BRAKE_RELEASE_M_S2 (-2.1f)
#define VIRTUAL_BRAKE_APS_ENGAGE_PCT 5.0f
#define VIRTUAL_BRAKE_APS_RELEASE_PCT 6.0f
#define VIRTUAL_BRAKE_MIN_HOLD_MS 100u
#define VIRTUAL_BRAKE_INPUT_TIMEOUT_MS 250u

typedef struct {
    bool active;
    uint32_t engaged_ms;
} virtual_brake_t;

/** FRD body X includes +g*sin(pitch) for positive nose-up grade. */
static inline float virtual_brake_net_accel(float body_x, float grade_rad) {
    if (!isfinite(grade_rad)) grade_rad = 0.0f;
    return body_x - 9.80665f * sinf(grade_rad);
}

/** Update the inferred brake state. Invalid or stale input clears the state. */
static inline bool virtual_brake_update(virtual_brake_t *state, uint32_t now_ms,
                                        bool valid, float forward_m_s2, float aps_pct) {
    if (!valid || !isfinite(forward_m_s2) || !isfinite(aps_pct)) {
        state->active = false;
    } else if (!state->active && aps_pct < VIRTUAL_BRAKE_APS_ENGAGE_PCT &&
               forward_m_s2 <= VIRTUAL_BRAKE_ENGAGE_M_S2) {
        state->active = true;
        state->engaged_ms = now_ms;
    } else if (state->active && now_ms - state->engaged_ms >= VIRTUAL_BRAKE_MIN_HOLD_MS &&
               (aps_pct >= VIRTUAL_BRAKE_APS_RELEASE_PCT ||
                forward_m_s2 >= VIRTUAL_BRAKE_RELEASE_M_S2)) {
        state->active = false;
    }
    return state->active;
}
