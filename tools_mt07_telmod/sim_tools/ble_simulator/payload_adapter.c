#include <math.h>

#include "bmi270_scale.h"
#include "telemetry_payload.h"

static int16_t raw_counts(double value) {
    return (int16_t)fmin(fmax(nearbyint(value), INT16_MIN), INT16_MAX);
}

__declspec(dllexport) void mt07_encode_imu(uint8_t *bytes, uint32_t timestamp,
                                          double ax, double ay, double az,
                                          double gx, double gy, double gz) {
    const double accel_scale = 32768.0 / (BMI270_ACCEL_RANGE_G * 9.80665);
    const double gyro_scale = 32768.0 * 180.0 / (BMI270_GYRO_RANGE_DPS * 3.14159265358979323846);
    const bmi270_sample_t sample = {
        .timestamp_ms = timestamp,
        .accel = {raw_counts(ax * accel_scale), raw_counts(ay * accel_scale), raw_counts(az * accel_scale)},
        .gyro = {raw_counts(gx * gyro_scale), raw_counts(gy * gyro_scale), raw_counts(gz * gyro_scale)},
    };
    telemetry_encode_imu(bytes, &sample);
}

__declspec(dllexport) void mt07_encode_position(uint8_t *bytes, uint32_t timestamp,
                                               int32_t latitude, int32_t longitude,
                                               int32_t speed_mm_s, uint8_t valid) {
    const gps_sample_t sample = {
        .timestamp_ms = timestamp,
        .latitude_e7 = latitude,
        .longitude_e7 = longitude,
        .altitude_mm = 250000,
        .speed_mm_s = speed_mm_s,
        .fix_type = valid ? 3 : 0,
        .satellites = valid ? 12 : 3,
        .position_valid = valid != 0,
    };
    telemetry_encode_gps(bytes, &sample);
}

__declspec(dllexport) void mt07_encode_gps(uint8_t *bytes, uint32_t timestamp,
                                          uint32_t epoch, int32_t north,
                                          int32_t east, uint8_t valid) {
    const gps_sample_t sample = {
        .timestamp_ms = timestamp,
        .epoch_ms = epoch,
        .north_mm_s = north,
        .east_mm_s = east,
        .speed_accuracy_mm_s = valid ? 90 : 2500,
        .position_valid = valid != 0,
    };
    telemetry_encode_gps_replay(bytes, &sample);
}
