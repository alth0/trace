#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Validity bits in the 20-byte extended CAN snapshot (GATT suffix 000c). */
typedef enum {
    VEH_ENGINE,
    VEH_FIRST_START,
    VEH_RESERVED_BRAKE, /**< Legacy validity bit, unused in current firmware. */
    VEH_TEMPERATURES,
    VEH_NEUTRAL,
    VEH_REAR_SPEED,
    VEH_APS,
    VEH_TPS,
    VEH_COMMANDED_TPS,
    VEH_FRONT_SPEED,
    VEH_PWR_DASH,
    VEH_SIGNAL_COUNT
} vehicle_signal_t;

#define VEH_VALID(signal) (UINT16_C(1) << (signal))
#define VEHICLE_PACKET_SIZE 20
/** New virtual-brake validity bit. Historical raw brake validity remains reserved at bit 2. */
#define VEH_VIRTUAL_BRAKE_VALID (UINT16_C(1) << 11)

/** Latest values in native CAN units. Each independently received field ages out. */
typedef struct {
    uint32_t timestamp_ms[VEH_SIGNAL_COUNT];
    uint16_t observed;
    uint16_t rpm;
    uint16_t rear_speed;
    uint16_t front_speed;
    uint16_t aps;
    uint16_t tps;
    uint8_t gear;
    uint8_t ecu_gear;
    uint8_t tcs;
    uint8_t pwr;
    uint8_t pwr_dash;
    uint8_t rear_pulses;
    uint8_t water_temp;
    uint8_t air_temp;
    uint8_t commanded_tps;
    bool starter;
    bool first_start;
    bool neutral;
} vehicle_can_sample_t;

/** Return the subset still fresh at the snapshot timestamp, across uptime wrap. */
static inline uint16_t vehicle_fresh_mask(const vehicle_can_sample_t *sample, uint32_t now_ms) {
    uint16_t fresh = 0;
    for (unsigned signal = 0; signal < VEH_SIGNAL_COUNT; ++signal) {
        uint32_t timeout = 500;
        if (signal == VEH_TEMPERATURES) timeout = 3500;
        if (signal == VEH_PWR_DASH) timeout = 2000;
        if ((sample->observed & VEH_VALID(signal)) &&
            now_ms - sample->timestamp_ms[signal] < timeout) {
            fresh |= VEH_VALID(signal);
        }
    }
    return fresh;
}
