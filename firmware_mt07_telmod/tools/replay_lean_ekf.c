/* Feed timestamp-ordered sensor records to the production lean EKF. */
#include "lean_ekf.h"
#include "lean_imu_frame.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 4) {
        fputs("Expected three IMU mounting angles in degrees.\n", stderr);
        return EXIT_FAILURE;
    }

    float mount[3][3];
    lean_mount_rotation(mount, strtof(argv[1], NULL), strtof(argv[2], NULL),
                        strtof(argv[3], NULL));
    lean_ekf_t filter = {0};
    char row[128];
    puts("time_s,roll_deg,pitch_deg,aiding,marked");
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
                         position_valid && accuracy <= 500);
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
            lean_estimate_t estimate;
            const double seconds = timestamp / 1000.0;
            if (lean_ekf_update(&filter, timestamp, accel, gyro, &estimate)) {
                printf("%.3f,%.6f,%.6f,%d,%u\n", seconds, estimate.roll_rad / LEAN_DEG_TO_RAD,
                       estimate.pitch_rad / LEAN_DEG_TO_RAD, (int)estimate.aiding, marked);
            } else {
                printf("%.3f,,,0,%u\n", seconds, marked);
            }
        }
    }

    return ferror(stdin) || fflush(stdout) == EOF ? EXIT_FAILURE : EXIT_SUCCESS;
}
