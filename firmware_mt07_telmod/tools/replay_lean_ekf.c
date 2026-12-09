/* Feed timestamp-ordered sensor records to the production lean EKF. */
#include "lean_ekf.h"
#include "lean_config.h"
#include "lean_imu_frame.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool positive_range(const char *text, float *value) {
    char *end;
    *value = strtof(text, &end);
    return end != text && *end == '\0' && isfinite(*value) && *value > 0.0f;
}

int main(int argc, char **argv) {
    const bool wheelies = argc > 1 && strcmp(argv[argc - 1], "--wheelies") == 0;
    argc -= wheelies;
    float gyro_range_dps = BMI270_GYRO_RANGE_DPS;
    if (argc >= 6 && strcmp(argv[argc - 2], "--gyro-range") == 0) {
        if (!positive_range(argv[argc - 1], &gyro_range_dps)) {
            fputs("Gyro range must be a positive finite number.\n", stderr);
            return EXIT_FAILURE;
        }
        argc -= 2;
    }
    if (argc != 4 && argc != 5) {
        fputs("Expected three mounting angles and optional accelerometer and gyro ranges.\n", stderr);
        return EXIT_FAILURE;
    }

    float accel_range_g = BMI270_ACCEL_RANGE_G;
    if (argc == 5 && !positive_range(argv[4], &accel_range_g)) {
        fputs("Accelerometer range must be a positive finite number.\n", stderr);
        return EXIT_FAILURE;
    }
    const float accel_ratio = accel_range_g / BMI270_ACCEL_RANGE_G;
    const float gyro_ratio = gyro_range_dps / BMI270_GYRO_RANGE_DPS;

    float mount[3][3];
    lean_mount_rotation(mount, strtof(argv[1], NULL), strtof(argv[2], NULL),
                        strtof(argv[3], NULL));
    lean_ekf_t filter = {0};
    char row[128];
    puts(wheelies ? "time_s,roll_deg,pitch_deg,aiding,marked,wheelie_active,wheelie_count,"
                    "wheelie_peak_pitch_deg,wheelie_duration_ms,wheelie_distance_m" :
                    "time_s,roll_deg,pitch_deg,aiding,marked");
    while (fgets(row, sizeof(row), stdin)) {
        uint32_t timestamp;
        if (row[0] == 'G') {
            uint32_t epoch, accuracy;
            int32_t north, east;
            unsigned position_valid;
            if (sscanf(row, "G,%" SCNu32 ",%" SCNu32 ",%" SCNd32 ",%" SCNd32
                       ",%" SCNu32 ",%u", &timestamp, &epoch, &north, &east,
                       &accuracy, &position_valid) != 6) {
                fputs("Could not read a GPS replay record.\n", stderr);
                return EXIT_FAILURE;
            }
            lean_ekf_gps(&filter, timestamp, epoch, north * 0.001f, east * 0.001f,
                         position_valid && accuracy <= CONFIG_MT07_GPS_MAX_SPEED_ERROR_MM_S);
        } else {
            int16_t raw_accel[3], raw_gyro[3];
            unsigned marked;
            if (sscanf(row, "I,%" SCNu32 ",%" SCNd16 ",%" SCNd16 ",%" SCNd16
                       ",%" SCNd16 ",%" SCNd16 ",%" SCNd16 ",%u", &timestamp,
                       &raw_accel[0], &raw_accel[1], &raw_accel[2],
                       &raw_gyro[0], &raw_gyro[1], &raw_gyro[2], &marked) != 8) {
                fputs("Could not read an IMU replay record.\n", stderr);
                return EXIT_FAILURE;
            }
            float accel[3], gyro[3];
            lean_imu_to_body(mount, raw_accel, raw_gyro, accel, gyro);
            for (unsigned axis = 0; axis < 3; ++axis) {
                accel[axis] *= accel_ratio;
                gyro[axis] *= gyro_ratio;
            }
            lean_estimate_t estimate;
            const double seconds = timestamp / 1000.0;
            if (lean_ekf_update(&filter, timestamp, accel, gyro, &estimate)) {
                printf("%.3f,%.6f,%.6f,%d,%u", seconds, estimate.roll_rad / LEAN_DEG_TO_RAD,
                       estimate.pitch_rad / LEAN_DEG_TO_RAD, (int)estimate.aiding, marked);
                if (wheelies) {
                    const lean_wheelie_t *event = &estimate.wheelie;
                    printf(",%d,%" PRIu32 ",%.6f,%" PRIu32 ",%.6f", event->wheelie_active,
                           event->wheelie_count, event->wheelie_peak_pitch_deg,
                           event->wheelie_duration_ms, event->wheelie_distance_m);
                }
            } else {
                printf("%.3f,,,0,%u%s", seconds, marked, wheelies ? ",,,,," : "");
            }
            putchar('\n');
        }
    }

    return ferror(stdin) || fflush(stdout) == EOF ? EXIT_FAILURE : EXIT_SUCCESS;
}
