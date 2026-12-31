#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { VV_FRONT, VV_REAR, VV_GNSS, VV_SOURCES } velocity_source_t;

typedef struct {
    float speed_variance[VV_SOURCES]; // (m/s)^2
    float jerk_density;               // white jerk spectral density, m^2/s^5
} velocity_noise_t;

extern const velocity_noise_t velocity_default_noise;

// Zero-initialize once per ride. Timestamps share one wrapping device clock.
typedef struct {
    uint32_t time_ms, last_update_ms, seen_ms[VV_SOURCES], accepted_ms[VV_SOURCES];
    float speed, acceleration, pvv, pva, paa;
    float observed[VV_SOURCES];
    unsigned seen, active, rejected;
    bool valid, disagreement;
} vehicle_velocity_t;

void velocity_predict(vehicle_velocity_t *v, const velocity_noise_t *noise, uint32_t now);
bool velocity_observe(vehicle_velocity_t *v, const velocity_noise_t *noise,
                      uint32_t now, velocity_source_t source, float speed);
