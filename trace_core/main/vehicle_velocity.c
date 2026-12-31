#include "vehicle_velocity.h"
#include <math.h>

// Experimental priors. CAN resolution does not describe tire or ECU uncertainty.
const velocity_noise_t velocity_default_noise = {
    .speed_variance = {0.04f, 0.04f, 0.09f},
    .jerk_density = 16.0f,
};
static const uint32_t freshness_ms[VV_SOURCES] = {300, 150, 300};

void velocity_predict(vehicle_velocity_t *v, const velocity_noise_t *noise, uint32_t now) {
    if (v->valid && (int32_t)(now - v->time_ms) < 0) return;
    const uint32_t elapsed = now - v->time_ms;
    v->time_ms = now;
    for (unsigned i = 0; i < VV_SOURCES; ++i) {
        if (now - v->accepted_ms[i] > freshness_ms[i]) v->active &= ~(1u << i);
        if (now - v->seen_ms[i] > freshness_ms[i]) v->seen &= ~(1u << i);
    }
    if ((v->seen & 3u) != 3u) v->disagreement = false;
    if (!v->active) v->valid = false;
    if (!v->valid || !elapsed) return;

    // Constant acceleration transition with integrated white jerk.
    const float dt = elapsed * 0.001f;
    const float q = noise->jerk_density * dt;
    v->speed = fmaxf(0, v->speed + dt * v->acceleration);
    v->pvv += dt * (2 * v->pva + dt * (v->paa + q / 3));
    v->pva += dt * (v->paa + q / 2);
    v->paa += q;
}

bool velocity_observe(vehicle_velocity_t *v, const velocity_noise_t *noise,
                      uint32_t now, velocity_source_t source, float speed) {
    if ((unsigned)source >= VV_SOURCES || !isfinite(speed) || speed < 0 || speed > 100 ||
        (v->valid && (int32_t)(now - v->time_ms) < 0)) return false;
    velocity_predict(v, noise, now);
    const unsigned bit = 1u << source;
    if ((v->seen & bit) && v->seen_ms[source] == now) return false;
    v->seen |= bit;
    v->seen_ms[source] = now;
    v->observed[source] = speed;
    float variance = noise->speed_variance[source];
    if (source != VV_GNSS && (v->seen & 3u) == 3u) {
        // Compare at the same time. Neither axle is a guaranteed ground reference.
        const unsigned other = source == VV_FRONT ? VV_REAR : VV_FRONT;
        const float dt = (now - v->seen_ms[other]) * 0.001f;
        const float projected = v->observed[other] + (v->valid ? v->acceleration * dt : 0);
        v->disagreement = fabsf(speed - projected) > fmaxf(1.0f, 0.05f * speed);
        if (v->disagreement) variance *= 16;
    }
    if (!v->valid) {
        v->speed = speed;
        v->acceleration = v->pva = 0;
        v->pvv = variance;
        v->paa = 25;
        v->valid = true;
    } else {
        const float residual = speed - v->speed;
        // Gate before disagreement inflation so a slipping wheel cannot widen its own gate.
        if (residual * residual > 25 * (v->pvv + noise->speed_variance[source])) {
            ++v->rejected;
            return false;
        }
        const float s = v->pvv + variance;
        const float kv = v->pvv / s, ka = v->pva / s;
        v->speed += kv * residual;
        v->acceleration += ka * residual;
        v->paa -= ka * v->pva;
        v->pva = ka * variance;
        v->pvv = kv * variance;
    }
    v->active |= bit;
    v->accepted_ms[source] = now;
    v->last_update_ms = now;
    return true;
}
