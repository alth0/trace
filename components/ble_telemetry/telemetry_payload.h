/**
 * @file telemetry_payload.h
 * @brief Encode the little-endian BLE telemetry values.
 */

#pragma once

#include <stdint.h>

#include "bmi270_sample.h"
#include "gps_sample.h"

/** Number of bytes in the IMU characteristic. */
#define IMU_PACKET_SIZE 16
/** Number of bytes in the GPS characteristic. */
#define GPS_PACKET_SIZE 20
/** Number of bytes in the GPS input for EKF replay. */
#define GPS_REPLAY_PACKET_SIZE 20

/**
 * @brief Encode a timestamp and six signed raw motion axes.
 * @param[out] bytes Destination with room for IMU_PACKET_SIZE bytes.
 * @param[in] sample Motion sample to encode.
 */
void telemetry_encode_imu(uint8_t bytes[IMU_PACKET_SIZE], const bmi270_sample_t *sample);

/**
 * @brief Encode the GPS fix, position, and ground speed.
 *
 * Coordinates, altitude, and speed are zero when the position is invalid.
 *
 * @param[out] bytes Destination with room for GPS_PACKET_SIZE bytes.
 * @param[in] sample Navigation sample to encode.
 */
void telemetry_encode_gps(uint8_t bytes[GPS_PACKET_SIZE], const gps_sample_t *sample);

/**
 * @brief Encode the timing, velocity, speed accuracy and fix validity for EKF replay.
 * @param[out] bytes Destination with room for GPS_REPLAY_PACKET_SIZE bytes.
 * @param[in] sample Navigation sample, including invalid fixes.
 */
void telemetry_encode_gps_replay(uint8_t bytes[GPS_REPLAY_PACKET_SIZE],
                                 const gps_sample_t *sample);
