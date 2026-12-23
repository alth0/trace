#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HIL_FRAME_COUNT 9
#define HIL_ALL_FRAMES ((UINT16_C(1) << HIL_FRAME_COUNT) - 1)
#define HIL_MAX_LINE 512

typedef enum {
    HIL_ENGINE,
    HIL_BRAKE,
    HIL_TEMPERATURES,
    HIL_NEUTRAL,
    HIL_REAR_SPEED,
    HIL_THROTTLE,
    HIL_COMMANDED,
    HIL_FRONT_SPEED,
    HIL_DASH_PWR,
} hil_frame_index_t;

typedef struct {
    uint16_t id;
    uint16_t period_ms;
    uint8_t min_dlc;
    uint8_t default_dlc;
    uint8_t base[8];
} hil_frame_definition_t;

typedef struct {
    uint8_t dlc;
    uint8_t base[8];
} hil_frame_config_t;

/** Raw integer fields of the supplied MT-07 CAN mapping. */
typedef struct {
    uint16_t rpm_raw;
    uint16_t rear_speed_raw;
    uint16_t front_speed_raw;
    uint16_t aps_raw;
    uint16_t tps_raw;
    uint8_t gear;
    uint8_t ecu_gear;
    uint8_t tcs;
    uint8_t pwr;
    uint8_t rear_pulses;
    uint8_t coolant_raw;
    uint8_t air_raw;
    uint8_t neutral_code;
    uint8_t commanded_raw;
    uint8_t dash_pwr;
    bool starter;
    bool first_start;
    bool brake;
} hil_signals_t;

typedef struct {
    uint32_t sequence;
    bool run;
    uint16_t enabled_mask;
    hil_signals_t signals;
    hil_frame_config_t frames[HIL_FRAME_COUNT];
} hil_config_t;

extern const hil_frame_definition_t hil_frames[HIL_FRAME_COUNT];

void hil_default_config(hil_config_t *config);
void hil_encode_frame(const hil_config_t *config, hil_frame_index_t index, uint8_t data[8]);

/** Parse a complete SET command atomically; line is modified by tokenization. */
bool hil_parse_set(char *line, hil_config_t *config);

/** Return the number of elapsed periods and advance the deadline without drift.
 * The scheduler sends at most one frame and counts any missed periods.
 */
uint32_t hil_due(uint64_t now_us, uint64_t *deadline_us, uint32_t period_us);
