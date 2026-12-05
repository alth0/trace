/**
 * @file telemetry_payload.c
 * @brief Implementation of the IMU and GPS binary characteristic formats.
 */

#include "telemetry_payload.h"

#include <string.h>

#include "os/endian.h"

void telemetry_encode_imu(uint8_t bytes[IMU_PACKET_SIZE], const bmi270_sample_t *sample) {
    put_le32(bytes, sample->timestamp_ms);
    for (unsigned axis = 0; axis < 3; ++axis) {
        put_le16(bytes + 4 + 2 * axis, (uint16_t)sample->accel[axis]);
        put_le16(bytes + 10 + 2 * axis, (uint16_t)sample->gyro[axis]);
    }
}

void telemetry_encode_gps(uint8_t bytes[GPS_PACKET_SIZE], const gps_sample_t *sample) {
    put_le32(bytes, sample->timestamp_ms);
    memset(bytes + 4, 0, 14);
    if (sample->position_valid) {
        put_le32(bytes + 4, (uint32_t)sample->latitude_e7);
        put_le32(bytes + 8, (uint32_t)sample->longitude_e7);
        put_le32(bytes + 12, (uint32_t)sample->altitude_mm);
        int32_t speed_cm_s = sample->speed_mm_s / 10;
        if (speed_cm_s < 0) {
            speed_cm_s = 0;
        } else if (speed_cm_s > UINT16_MAX) {
            speed_cm_s = UINT16_MAX;
        }
        put_le16(bytes + 16, (uint16_t)speed_cm_s);
    }
    bytes[18] = (sample->fix_type & 0x0F) | (sample->position_valid ? 0x80 : 0);
    bytes[19] = sample->satellites;
}
