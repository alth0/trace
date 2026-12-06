/* Native simulation of a level-road trajectory with a GPS outage. */
#include "lean_ekf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define GRAVITY 9.80665f
#define RAD_TO_DEG 57.29577951308232f
#define DURATION_MS 36000
#define IMU_STEP_MS 10
#define GPS_STEP_MS 100

typedef struct {
    float value;
    float rate;
} profile_t;

static profile_t transition(float time, float start, float duration) {
    const float u = (time - start) / duration;
    if (u <= 0.0f) {
        return (profile_t){0};
    }
    if (u >= 1.0f) {
        return (profile_t){.value = 1.0f};
    }
    return (profile_t){u * u * (3.0f - 2.0f * u), 6.0f * u * (1.0f - u) / duration};
}

static profile_t pulse(float time, float start, float finish, float ramp, float peak) {
    const profile_t rise = transition(time, start, ramp);
    const profile_t fall = transition(time, finish - ramp, ramp);
    return (profile_t){peak * (rise.value - fall.value), peak * (rise.rate - fall.rate)};
}

static float noise(uint32_t *seed, float amplitude) {
    *seed = *seed * UINT32_C(1664525) + UINT32_C(1013904223);
    return amplitude * (2.0f * (float)(*seed >> 8) / 16777216.0f - 1.0f);
}

static bool parse_time(const char *text, float *value) {
    char *end;
    *value = strtof(text, &end);
    return end != text && *end == '\0' && isfinite(*value);
}

int main(int argc, char **argv) {
    // With no outage arguments, keep GPS active for the whole run.
    float outage_start = DURATION_MS * 0.001f + 1.0f;
    float outage_end = outage_start;
    if (argc != 1 && (argc != 3 || !parse_time(argv[1], &outage_start) ||
        !parse_time(argv[2], &outage_end) || outage_start < 0.0f ||
        outage_end <= outage_start || outage_end > DURATION_MS * 0.001f)) {
        fprintf(stderr, "Usage: %s [outage-start-s outage-end-s]\n", argv[0]);
        return EXIT_FAILURE;
    }

    lean_ekf_t filter = {0};
    uint32_t imu_seed = 7;
    uint32_t gps_seed = 13;
    float heading = 0.0f;
    float previous_yaw_rate = 0.0f;

    puts("time_s,truth_roll_deg,estimate_roll_deg,error_deg,aiding,gps_available");
    for (uint32_t t_ms = 0; t_ms <= DURATION_MS; t_ms += IMU_STEP_MS) {
        const float t = t_ms * 0.001f;
        const profile_t speed = pulse(t, 2.0f, 36.0f, 4.0f, 12.0f);
        const profile_t right = pulse(t, 7.0f, 17.0f, 2.0f, 0.5f);
        const profile_t left = pulse(t, 20.0f, 30.0f, 2.0f, -0.42f);
        const float yaw_rate = right.value + left.value;
        const float lateral = speed.value * yaw_rate;
        const float lateral_rate = speed.rate * yaw_rate + speed.value * (right.rate + left.rate);
        const float roll = atan2f(lateral, GRAVITY);
        const float roll_rate = GRAVITY * lateral_rate / (GRAVITY * GRAVITY + lateral * lateral);
        const float sr = sinf(roll);
        const float cr = cosf(roll);

        heading += 0.5f * (previous_yaw_rate + yaw_rate) * (IMU_STEP_MS * 0.001f);
        previous_yaw_rate = yaw_rate;
        const bool gps_available = t < outage_start || t >= outage_end;
        if (t_ms % GPS_STEP_MS == 0) {
            // Advance the noise stream even during the outage so both runs
            // see identical measurements once GPS becomes available again.
            const float north = speed.value * cosf(heading) + noise(&gps_seed, 0.03f);
            const float east = speed.value * sinf(heading) + noise(&gps_seed, 0.03f);
            if (gps_available) {
                lean_ekf_gps(&filter, t_ms, t_ms, north, east, true);
            }
        }

        // Ideal specific force on a level road, expressed in the leaned body frame.
        float accel[3] = {speed.rate, cr * lateral - sr * GRAVITY,
                          -sr * lateral - cr * GRAVITY};
        // Pitch is zero, so the turn contributes to both body Y and Z gyro rates.
        const float drift = 0.0012f * fmaxf(t - 2.0f, 0.0f);
        float gyro[3] = {roll_rate + 0.011f + drift, sr * yaw_rate - 0.008f, cr * yaw_rate};
        for (unsigned axis = 0; axis < 3; ++axis) {
            accel[axis] += noise(&imu_seed, 0.08f);
            gyro[axis] += noise(&imu_seed, 0.0015f);
        }

        lean_estimate_t estimate;
        if (lean_ekf_update(&filter, t_ms, accel, gyro, &estimate)) {
            printf("%.2f,%.6f,%.6f,%.6f,%d,%d\n", t, roll * RAD_TO_DEG,
                   estimate.roll_rad * RAD_TO_DEG, (estimate.roll_rad - roll) * RAD_TO_DEG,
                   (int)estimate.aiding, gps_available);
        } else {
            printf("%.2f,%.6f,,,0,%d\n", t, roll * RAD_TO_DEG, gps_available);
        }
    }

    return ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}
