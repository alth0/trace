#pragma once

#include "lean_ekf.h"

enum {
    LIVE_STEP_MS = 10,
    LIVE_GPS_PERIOD_MS = 100,
    LIVE_MAX_GPS_LATENCY_MS = 250,
    LIVE_GPS_QUEUE_SIZE = LIVE_MAX_GPS_LATENCY_MS / LIVE_GPS_PERIOD_MS + 2,
};

typedef struct {
    float target_roll_deg;
    float target_speed_kmh;
    float longitudinal_m_s2;
    float bias_drift_deg_s2[2];
    float vibration;
    uint32_t gps_latency_ms;
    bool gps_dropout;
    bool bump;
    bool wheelie;
    bool reset;
} live_controls_t;

typedef struct {
    float true_roll_deg;
    float true_pitch_deg;
    float roll_deg;
    float pitch_deg;
    float bias_x_deg_s;
    float speed_kmh;
    float longitudinal_m_s2;
    lean_aiding_t aiding;
    bool valid;
    bool gps_aided;
    bool dynamic_hold;
    bool bump;
    lean_wheelie_t wheelie;
} live_sample_t;

typedef struct {
    uint32_t epoch_ms;
    uint32_t receive_ms;
    float north;
    float east;
} live_fix_t;

typedef struct {
    lean_ekf_t filter;
    uint32_t time_ms;
    float roll, roll_rate, pitch, yaw_rate;
    float heading, speed_m_s;
    float gyro_bias[2];
    unsigned bump_steps;
    uint32_t wheelie_elapsed_ms;
    live_fix_t pending[LIVE_GPS_QUEUE_SIZE];
    unsigned pending_count;
} live_sim_t;

/* Advance the plant, sensor transport and production filter by one 100 Hz tick. */
live_sample_t live_sim_step(live_sim_t *sim, const live_controls_t *controls);
