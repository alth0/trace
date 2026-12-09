#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Decoded u-blox NAV-PVT sample in its native integer units. */
typedef struct {
    uint32_t timestamp_ms;  /**< Device uptime in milliseconds. */
    uint32_t epoch_ms;      /**< GPS time of week at the navigation epoch, in milliseconds. */
    int32_t north_mm_s;     /**< North velocity in millimeters per second. */
    int32_t east_mm_s;      /**< East velocity in millimeters per second. */
    uint32_t speed_accuracy_mm_s; /**< Receiver's speed accuracy estimate. */
    int32_t latitude_e7;    /**< Latitude in 10^-7 degrees. */
    int32_t longitude_e7;   /**< Longitude in 10^-7 degrees. */
    int32_t altitude_mm;    /**< Altitude above mean sea level in millimeters. */
    int32_t speed_mm_s;     /**< Ground speed in millimeters per second. */
    uint8_t fix_type;       /**< UBX fix type. */
    uint8_t satellites;     /**< Satellites used in the solution. */
    bool position_valid;   /**< The UBX solution has valid position data. */
} gps_sample_t;
