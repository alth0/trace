/* Native simulation of nominal and stressed MT-07 trajectories. */
#include "lean_ekf.h"
#include "lean_imu_frame.h"
#include "sim_imu.h"
#include "lean_mount_calibration.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GRAVITY 9.80665f
#define RAD_TO_DEG 57.29577951308232f
#define DURATION_MS 36000
#define IMU_STEP_MS 10
#define GPS_STEP_MS 100
#define STRESS_DURATION_MS 19000u
#define STRESS_BRAKE_START_S 10.50f
#define STRESS_TURN_IN_END_S 12.80f
#define STRESS_BUMP_DURATION_MS 20u
#define STRESS_GPS_LATENCY_MS 120
#define STRESS_GPS_JITTER_MS 20.0f
#define STRESS_ENGINE_HZ 85.0
#define STRESS_PI 3.14159265358979323846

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

typedef struct {
    float longitudinal;
    profile_t roll;
    profile_t pitch;
} stress_profile_t;

typedef struct {
    float speed;
    float heading;
    float north;
    float east;
    float up;
    float vertical_velocity;
    float previous_longitudinal;
    float previous_yaw_rate;
    float previous_upward;
} stress_path_t;

typedef struct {
    uint32_t epoch_ms;
    uint32_t receive_ms;
    float north_m_s;
    float east_m_s;
} stress_gps_t;

typedef struct {
    int16_t accel[3];
    int16_t gyro[3];
} raw_imu_t;

enum {
    STRESS_ALIGNED,
    STRESS_UNTARED,
    STRESS_TARED,
    STRESS_NO_BUMPS,
    STRESS_INSTANT_GPS,
    STRESS_FILTER_COUNT
};

static stress_profile_t stress_profile(float time) {
    // The launch pulse has a six-second area at unit amplitude.
    const profile_t launch = pulse(time, 3.0f, 9.5f, 0.50f, 28.0f / 6.0f);
    const profile_t brake = transition(time, STRESS_BRAKE_START_S, 0.20f);
    const profile_t brake_release = transition(time, 11.80f, 1.0f);
    const profile_t exit_accel = pulse(time, 13.50f, 15.90f, 0.25f, 5.0f);
    const profile_t corner_in = transition(time, 11.65f, STRESS_TURN_IN_END_S - 11.65f);
    const profile_t flick = transition(time, 14.05f, 0.95f);
    const profile_t corner_out = transition(time, 16.15f, 1.10f);
    const profile_t dive = transition(time, 10.52f, 0.35f);
    const profile_t rise = transition(time, 11.88f, 0.95f);
    const profile_t squat = pulse(time, 13.54f, 16.10f, 0.35f, 4.0f);
    return (stress_profile_t){
        .longitudinal = launch.value - 7.0f * (brake.value - brake_release.value) + exit_accel.value,
        .roll = {
            35.0f * LEAN_DEG_TO_RAD * (corner_in.value - 2.0f * flick.value + corner_out.value),
            35.0f * LEAN_DEG_TO_RAD * (corner_in.rate - 2.0f * flick.rate + corner_out.rate),
        },
        .pitch = {
            LEAN_DEG_TO_RAD * (-5.0f * (dive.value - rise.value) + squat.value),
            LEAN_DEG_TO_RAD * (-5.0f * (dive.rate - rise.rate) + squat.rate),
        },
    };
}

static bool during_bump(uint32_t time_ms, uint32_t start_ms) {
    return time_ms >= start_ms && time_ms - start_ms < STRESS_BUMP_DURATION_MS;
}

static float road_bump(uint32_t time_ms, uint32_t start_ms) {
    if (!during_bump(time_ms, start_ms)) {
        return 0.0f;
    }
    const double phase = 2.0 * STRESS_PI * (time_ms - start_ms) / STRESS_BUMP_DURATION_MS;
    // The symmetric impulse peaks at +2.5 g and has zero net change of vertical velocity.
    return (float)(1.25 * GRAVITY * (cos(2.0 * phase) - cos(phase)));
}

static float advance_stress_path(stress_path_t *path, const stress_profile_t *profile,
                                 float upward, float dt) {
    const float previous_north = path->speed * cosf(path->heading);
    const float previous_east = path->speed * sinf(path->heading);
    path->speed += 0.5f * dt * (path->previous_longitudinal + profile->longitudinal);
    // Coordinate the turn on level ground with ground-track heading equal to bike heading.
    const float yaw_rate = path->speed > 0.1f ? GRAVITY * tanf(profile->roll.value) / path->speed : 0.0f;
    path->heading += 0.5f * dt * (path->previous_yaw_rate + yaw_rate);
    path->north += 0.5f * dt * (previous_north + path->speed * cosf(path->heading));
    path->east += 0.5f * dt * (previous_east + path->speed * sinf(path->heading));
    const float previous_vertical_velocity = path->vertical_velocity;
    path->vertical_velocity += 0.5f * dt * (path->previous_upward + upward);
    path->up += 0.5f * dt * (previous_vertical_velocity + path->vertical_velocity);
    path->previous_longitudinal = profile->longitudinal;
    path->previous_yaw_rate = yaw_rate;
    path->previous_upward = upward;
    return yaw_rate;
}

static void stress_imu_vectors(const stress_profile_t *profile, float lateral, float yaw_rate,
                               float upward, float time, uint32_t *seed, float accel[3],
                               float clean_accel[3], float gyro[3]) {
    const float roll = profile->roll.value;
    const float pitch = profile->pitch.value;
    const float sr = sinf(roll), cr = cosf(roll), cp = cosf(pitch);
    sim_body_specific_force(roll, pitch, profile->longitudinal, lateral, upward, accel);
    sim_body_specific_force(roll, pitch, profile->longitudinal, lateral, 0.0f, clean_accel);
    gyro[0] = profile->roll.rate - yaw_rate * sinf(pitch) + 0.011f + 0.0012f * fmaxf(time - 2.0f, 0.0f);
    gyro[1] = cr * profile->pitch.rate + sr * cp * yaw_rate - 0.008f;
    gyro[2] = -sr * profile->pitch.rate + cr * cp * yaw_rate;
    // Sample the continuous engine tone at the same 100 Hz cadence as the nominal IMU.
    const float throttle = transition(time, 3.0f, 0.40f).value;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const double phase = 2.0 * STRESS_PI * (STRESS_ENGINE_HZ * time + axis / 3.0);
        const float accel_noise = noise(seed, 0.08f) + 2.5f * throttle * (float)sin(phase);
        accel[axis] += accel_noise;
        clean_accel[axis] += accel_noise;
        gyro[axis] += noise(seed, 0.0015f) + 0.015f * throttle * (float)cos(phase);
    }
}

static raw_imu_t encode_stress_imu(float body_from_sensor[3][3], const float accel[3],
                                  const float gyro[3]) {
    raw_imu_t raw;
    for (unsigned axis = 0; axis < 3; ++axis) {
        float sensor_accel = 0.0f, sensor_gyro = 0.0f;
        for (unsigned body_axis = 0; body_axis < 3; ++body_axis) {
            // The transpose of the tare matrix introduces the physical sensor misalignment.
            sensor_accel += body_from_sensor[body_axis][axis] * accel[body_axis];
            sensor_gyro += body_from_sensor[body_axis][axis] * gyro[body_axis];
        }
        raw.accel[axis] = sim_quantize_imu(sensor_accel, LEAN_BMI270_ACCEL_SCALE);
        raw.gyro[axis] = sim_quantize_imu(sensor_gyro, LEAN_BMI270_GYRO_SCALE);
    }
    return raw;
}

static stress_gps_t sample_stress_gps(const stress_path_t *path, uint32_t time_ms, uint32_t *seed) {
    float spike = 0.0f;
    switch (time_ms) {
        case 11200: spike = 1.0f; break;
        case 13600: spike = -0.85f; break;
        case 15400: spike = 1.05f; break;
    }
    const int delay = STRESS_GPS_LATENCY_MS + (int)lroundf(noise(seed, STRESS_GPS_JITTER_MS));
    const float north = path->speed * cosf(path->heading) + noise(seed, 0.12f) + spike;
    const float east = path->speed * sinf(path->heading) + noise(seed, 0.12f) - 0.6f * spike;
    return (stress_gps_t){time_ms, time_ms + (uint32_t)delay, north, east};
}

static float vector_distance(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void write_stress_row(uint32_t time_ms, const stress_profile_t *profile, const stress_path_t *path,
                             float upward, bool bump, const stress_gps_t *last_fix, unsigned rejected_fixes,
                             bool tare_ready, const float tilt[2], lean_ekf_t filters[STRESS_FILTER_COUNT],
                             float accel[STRESS_FILTER_COUNT][3], float gyro[STRESS_FILTER_COUNT][3]) {
    const float time = time_ms * 0.001f;
    const bool brake_turn_in = time >= STRESS_BRAKE_START_S && time < STRESS_TURN_IN_END_S;
    printf("%.2f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,",
           time, profile->roll.value * RAD_TO_DEG, profile->pitch.value * RAD_TO_DEG,
           path->speed, profile->longitudinal, path->north, path->east, path->up, upward, brake_turn_in, bump);
    if (last_fix->receive_ms != 0) {
        printf("%u,%u", (unsigned)last_fix->epoch_ms, (unsigned)last_fix->receive_ms);
    } else {
        putchar(',');
    }
    printf(",%u", rejected_fixes);
    if (tare_ready) {
        printf(",%.6f,%.6f", tilt[0], tilt[1]);
        for (unsigned index = 0; index < STRESS_FILTER_COUNT; ++index) {
            const unsigned input = index == STRESS_INSTANT_GPS ? STRESS_TARED : index;
            lean_estimate_t estimate;
            putchar(',');
            if (lean_ekf_update(&filters[index], time_ms, accel[input], gyro[input], &estimate)) {
                printf("%.6f", estimate.roll_rad * RAD_TO_DEG);
            }
        }
        printf(",%.6f,%.6f,%.6f,%.6f",
               vector_distance(accel[STRESS_UNTARED], accel[STRESS_ALIGNED]),
               vector_distance(accel[STRESS_TARED], accel[STRESS_ALIGNED]),
               vector_distance(gyro[STRESS_UNTARED], gyro[STRESS_ALIGNED]),
               vector_distance(gyro[STRESS_TARED], gyro[STRESS_ALIGNED]));
    } else {
        for (unsigned column = 0; column < 2 + STRESS_FILTER_COUNT + 4; ++column) {
            putchar(',');
        }
    }
    putchar('\n');
}

static int run_stress(void) {
    lean_ekf_t filters[STRESS_FILTER_COUNT] = {0};
    lean_mount_calibration_t tare;
    lean_mount_calibration_start(&tare, 0);
    float identity[3][3], physical_mount[3][3], measured_mount[3][3], tilt[2] = {0};
    lean_mount_rotation(identity, 0.0f, 0.0f, 0.0f);
    lean_mount_rotation(physical_mount, 4.0f, -6.0f, 0.0f);
    bool tare_ready = false;
    stress_path_t path = {0};
    // At 10 Hz with at most 140 ms of latency, no more than two fixes are in flight.
    stress_gps_t queued[3], delivered = {0};
    unsigned next_fix = 0, delivered_count = 0, rejected_fixes = 0;
    uint32_t imu_seed = 7, gps_seed = 13;

    puts("time_s,truth_roll_deg,truth_pitch_deg,speed_m_s,longitudinal_m_s2,north_m,east_m,"
         "up_m,upward_m_s2,brake_turn_in,road_bump,gps_epoch_ms,gps_receive_ms,gps_rejected_fixes,"
         "tare_roll_deg,tare_pitch_deg,aligned_roll_deg,untared_roll_deg,tared_roll_deg,"
         "no_bumps_roll_deg,instant_gps_roll_deg,untared_accel_frame_error_m_s2,"
         "tared_accel_frame_error_m_s2,untared_gyro_frame_error_rad_s,tared_gyro_frame_error_rad_s");
    for (uint32_t time_ms = 0; time_ms <= STRESS_DURATION_MS; ++time_ms) {
        const float time = time_ms * 0.001f;
        const stress_profile_t profile = stress_profile(time);
        const bool bump = during_bump(time_ms, 13120u) || during_bump(time_ms, 15430u);
        const float upward = road_bump(time_ms, 13120u) + road_bump(time_ms, 15430u);
        const float yaw_rate = advance_stress_path(&path, &profile, upward, time_ms == 0 ? 0.0f : 0.001f);

        if (time_ms % GPS_STEP_MS == 0) {
            const stress_gps_t fix = sample_stress_gps(&path, time_ms, &gps_seed);
            queued[next_fix++ % 3] = fix;
            lean_ekf_gps(&filters[STRESS_INSTANT_GPS], fix.epoch_ms, fix.epoch_ms,
                         fix.north_m_s, fix.east_m_s, true);
        }
        if (delivered_count < next_fix && queued[delivered_count % 3].receive_ms == time_ms) {
            delivered = queued[delivered_count++ % 3];
            for (unsigned index = 0; index < STRESS_INSTANT_GPS; ++index) {
                lean_ekf_gps(&filters[index], delivered.receive_ms, delivered.epoch_ms,
                             delivered.north_m_s, delivered.east_m_s, true);
            }
            if (filters[STRESS_TARED].gps_ms != delivered.receive_ms) {
                ++rejected_fixes;
            }
        }
        if (time_ms % IMU_STEP_MS != 0) {
            continue;
        }
        float observed_accel[3], clean_accel[3], observed_gyro[3];
        stress_imu_vectors(&profile, path.speed * yaw_rate, yaw_rate, upward, time, &imu_seed,
                           observed_accel, clean_accel, observed_gyro);
        const raw_imu_t mounted = encode_stress_imu(physical_mount, observed_accel, observed_gyro);
        if (!tare_ready) {
            const lean_mount_result_t result = lean_mount_calibration_sample(
                &tare, time_ms, mounted.accel, mounted.gyro, false, tilt);
            if (result == LEAN_MOUNT_REJECTED || (result != LEAN_MOUNT_READY && time_ms >= 3000u)) {
                fputs("Stress test tare did not complete before launch.\n", stderr);
                return EXIT_FAILURE;
            }
            if (result == LEAN_MOUNT_READY) {
                lean_mount_rotation(measured_mount, tilt[0], tilt[1], 0.0f);
                tare_ready = true;
            }
        }
        float accel[STRESS_FILTER_COUNT][3], gyro[STRESS_FILTER_COUNT][3];
        if (tare_ready) {
            const raw_imu_t aligned = encode_stress_imu(identity, observed_accel, observed_gyro);
            const raw_imu_t no_bumps = encode_stress_imu(physical_mount, clean_accel, observed_gyro);
            lean_imu_to_body(identity, aligned.accel, aligned.gyro, accel[STRESS_ALIGNED], gyro[STRESS_ALIGNED]);
            lean_imu_to_body(identity, mounted.accel, mounted.gyro, accel[STRESS_UNTARED], gyro[STRESS_UNTARED]);
            lean_imu_to_body(measured_mount, mounted.accel, mounted.gyro, accel[STRESS_TARED], gyro[STRESS_TARED]);
            lean_imu_to_body(measured_mount, no_bumps.accel, no_bumps.gyro, accel[STRESS_NO_BUMPS], gyro[STRESS_NO_BUMPS]);
        }
        write_stress_row(time_ms, &profile, &path, upward, bump, &delivered, rejected_fixes,
                         tare_ready, tilt, filters, accel, gyro);
    }
    return ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}

static float wheelie_scenario_speed(float time_s) {
    return fminf(12.0f, fmaxf(0.0f, 3.0f * (time_s - 1.0f)));
}

static int run_wheelie(void) {
    const uint32_t lift_ms = 20000;
    lean_ekf_t filter = {0};
    float previous_speed = 0.0f, previous_pitch = 0.0f;
    puts("time_s,grade_deg,true_pitch_deg,pitch_deg,truth_wheelie,active,count,peak_deg,duration_ms,distance_m");
    for (uint32_t t = 0; t <= 23000; t += IMU_STEP_MS) {
        const float seconds = t * 0.001f;
        const float grade = 10.0f * transition(seconds, 5.0f, 7.0f).value;
        const bool lifted = t >= lift_ms && t < lift_ms + SIM_WHEELIE_DURATION_MS;
        const float extra_pitch = lifted ? sim_wheelie_lift_deg(t - lift_ms) : 0.0f;
        const float pitch = (grade + extra_pitch) * LEAN_DEG_TO_RAD;
        const float speed = wheelie_scenario_speed(seconds);
        const float forward = (speed - previous_speed) / (IMU_STEP_MS * 0.001f);
        const float gyro[3] = {0.0f, (pitch - previous_pitch) / (IMU_STEP_MS * 0.001f), 0.0f};
        previous_speed = speed;
        previous_pitch = pitch;
        float accel[3];
        // Add an unmodeled force once the wheel is well into the lift.
        const bool airborne = extra_pitch > 15.0f;
        sim_body_specific_force(0.0f, pitch, forward + (airborne ? 1.5f : 0.0f),
                                 0.0f, airborne ? -1.0f : 0.0f, accel);
        if (t >= 120 && (t - 120) % GPS_STEP_MS == 0) {
            const uint32_t epoch = t - 120;
            lean_ekf_gps(&filter, t, epoch, wheelie_scenario_speed(epoch * 0.001f), 0.0f, true);
        }
        lean_estimate_t estimate;
        if (lean_ekf_update(&filter, t, accel, gyro, &estimate)) {
            const lean_wheelie_t *event = &estimate.wheelie;
            printf("%.2f,%.5f,%.5f,%.5f,%d,%d,%" PRIu32 ",%.5f,%" PRIu32 ",%.5f\n",
                   seconds, grade, grade + extra_pitch, estimate.pitch_rad * RAD_TO_DEG,
                   lifted, event->wheelie_active, event->wheelie_count,
                   event->wheelie_peak_pitch_deg, event->wheelie_duration_ms, event->wheelie_distance_m);
        }
    }
    return ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}

static bool parse_time(const char *text, float *value) {
    char *end;
    *value = strtof(text, &end);
    return end != text && *end == '\0' && isfinite(*value);
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--stress") == 0) {
        return run_stress();
    }
    if (argc == 2 && strcmp(argv[1], "--wheelie") == 0) {
        return run_wheelie();
    }
    // With no outage arguments, keep GPS active for the whole run.
    float outage_start = DURATION_MS * 0.001f + 1.0f;
    float outage_end = outage_start;
    if (argc != 1 && (argc != 3 || !parse_time(argv[1], &outage_start) ||
        !parse_time(argv[2], &outage_end) || outage_start < 0.0f ||
        outage_end <= outage_start || outage_end > DURATION_MS * 0.001f)) {
        fprintf(stderr, "Usage: %s [--stress | --wheelie | outage-start-s outage-end-s]\n", argv[0]);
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
