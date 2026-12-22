#include "vehicle_can_decode.h"

static void observed(vehicle_can_sample_t *sample, vehicle_signal_t signal, uint32_t timestamp_ms) {
    sample->observed |= VEH_VALID(signal);
    sample->timestamp_ms[signal] = timestamp_ms;
}

bool vehicle_can_decode(vehicle_can_sample_t *sample, uint32_t id,
                        const uint8_t *b, size_t length, uint32_t now) {
    switch (id) {
    case 0x27C:
        if (length < 5) return false;
        sample->rpm = (uint16_t)(((((uint32_t)b[0] << 8) | b[1]) * 100u + 128u) / 256u);
        sample->rear_pulses = b[2];
        sample->ecu_gear = (b[3] >> 5) & 7;
        sample->tcs = (b[3] >> 1) & 15;
        sample->starter = (b[3] & 1) != 0;
        sample->gear = b[4] & 7;
        sample->pwr = b[4] >> 6;
        observed(sample, VEH_ENGINE, now);
        if (length >= 7) {
            sample->first_start = (b[6] >> 7) != 0;
            observed(sample, VEH_FIRST_START, now);
        } else {
            sample->observed &= ~VEH_VALID(VEH_FIRST_START);
        }
        return true;
    case 0x383:
        if (length < 5) return false;
        sample->brake = ((b[4] >> 3) & 1) != 0;
        observed(sample, VEH_BRAKE, now);
        return true;
    case 0x512:
        if (length < 2) return false;
        sample->water_temp = b[0];
        sample->air_temp = b[1];
        observed(sample, VEH_TEMPERATURES, now);
        return true;
    case 0x751:
        if (length < 7) return false;
        if (b[6] == 0x60 || b[6] == 0x70 || b[6] == 0x00) {
            sample->neutral = b[6] != 0;
            observed(sample, VEH_NEUTRAL, now);
        } else {
            sample->observed &= ~VEH_VALID(VEH_NEUTRAL);
        }
        return true;
    case 0x756:
        if (length < 4) return false;
        sample->rear_speed = (uint16_t)(((b[3] >> 4) << 12) | ((b[1] & 15) << 8) |
                                        (b[0] & 0xF0) | (b[2] >> 4));
        observed(sample, VEH_REAR_SPEED, now);
        return true;
    case 0x758:
        if (length < 3) return false;
        sample->tps = (uint16_t)(((b[0] >> 4) << 8) | b[2]);
        observed(sample, VEH_TPS, now);
        if (length >= 8) {
            sample->aps = (uint16_t)(((b[7] & 15) << 12) | ((b[6] & 15) << 8) | b[5]);
            observed(sample, VEH_APS, now);
        } else {
            sample->observed &= ~VEH_VALID(VEH_APS);
        }
        return true;
    case 0x759:
        if (length < 3) return false;
        sample->commanded_tps = (uint8_t)((b[0] & 0xF0) | (b[2] >> 4));
        observed(sample, VEH_COMMANDED_TPS, now);
        return true;
    case 0x765:
        if (length < 7) return false;
        sample->front_speed = (uint16_t)(((b[0] >> 4) << 12) | ((b[2] >> 4) << 8) |
                                         ((b[6] >> 4) << 4) | (b[3] & 15));
        observed(sample, VEH_FRONT_SPEED, now);
        return true;
    case 0x76E:
        if (length < 2) return false;
        if (b[1] <= 3) {
            sample->pwr_dash = b[1];
            observed(sample, VEH_PWR_DASH, now);
        } else {
            sample->observed &= ~VEH_VALID(VEH_PWR_DASH);
        }
        return true;
    default:
        return false;
    }
}
