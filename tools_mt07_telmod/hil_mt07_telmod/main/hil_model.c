#include "hil_model.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* The supplied mt07.csv contains DLC 7 for 0x27C and DLC 8 for 0x751.
 * Use representative captured payloads as templates. Other frames have
 * known fields but no captured DLC or reserved bytes, so default to 8/zero.
 */
const hil_frame_definition_t hil_frames[HIL_FRAME_COUNT] = {
    [HIL_ENGINE]       = {0x27C,   10, 7, 7, {0, 0, 0, 0x04, 0x40, 0, 0x30, 0}},
    [HIL_383_TEMPLATE]        = {0x383,  100, 5, 8, {0}},
    [HIL_TEMPERATURES] = {0x512, 1000, 2, 8, {0}},
    [HIL_NEUTRAL]      = {0x751,   10, 7, 8, {0x80, 0, 0x04, 0x02, 0x40, 0, 0x60, 0}},
    [HIL_REAR_SPEED]   = {0x756,   50, 4, 8, {0}},
    [HIL_THROTTLE]     = {0x758,   50, 8, 8, {0}},
    [HIL_COMMANDED]    = {0x759,   50, 3, 8, {0}},
    [HIL_FRONT_SPEED]  = {0x765,  100, 7, 8, {0}},
    [HIL_DASH_PWR]     = {0x76E,  500, 2, 8, {0}},
};

void hil_default_config(hil_config_t *config) {
    *config = (hil_config_t){
        .enabled_mask = HIL_ALL_FRAMES,
        .signals = {
            .tcs = 2,
            .pwr = 2,
            .dash_pwr = 2,
            .coolant_raw = 80,
            .air_raw = 80,
            .neutral_code = 0x60,
        },
    };
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        config->frames[i].dlc = hil_frames[i].default_dlc;
        memcpy(config->frames[i].base, hil_frames[i].base, 8);
    }
}

void hil_encode_frame(const hil_config_t *config, hil_frame_index_t index, uint8_t b[8]) {
    const hil_signals_t *s = &config->signals;
    memcpy(b, config->frames[index].base, 8);
    switch (index) {
    case HIL_ENGINE:
        b[0] = (uint8_t)(s->rpm_raw >> 8);
        b[1] = (uint8_t)s->rpm_raw;
        b[2] = s->rear_pulses;
        b[3] = (uint8_t)((s->ecu_gear << 5) | (s->tcs << 1) | s->starter);
        b[4] = (uint8_t)((b[4] & 0x38) | ((s->pwr - 1) << 6) | s->gear);
        b[6] = (uint8_t)((b[6] & 0x7F) | (s->first_start ? 0x80 : 0));
        break;
    case HIL_383_TEMPLATE:
        // Preserve the supplied raw template. No brake signal is decoded.
        break;
    case HIL_TEMPERATURES:
        b[0] = s->coolant_raw;
        b[1] = s->air_raw;
        break;
    case HIL_NEUTRAL:
        b[6] = s->neutral_code;
        break;
    case HIL_REAR_SPEED:
        b[3] = (uint8_t)((b[3] & 0x0F) | ((s->rear_speed_raw >> 8) & 0xF0));
        b[1] = (uint8_t)((b[1] & 0xF0) | ((s->rear_speed_raw >> 8) & 0x0F));
        b[0] = (uint8_t)((b[0] & 0x0F) | (s->rear_speed_raw & 0xF0));
        b[2] = (uint8_t)((b[2] & 0x0F) | ((s->rear_speed_raw & 0x0F) << 4));
        break;
    case HIL_THROTTLE:
        b[7] = (uint8_t)((b[7] & 0xF0) | (s->aps_raw >> 12));
        b[6] = (uint8_t)((b[6] & 0xF0) | ((s->aps_raw >> 8) & 0x0F));
        b[5] = (uint8_t)s->aps_raw;
        b[0] = (uint8_t)((b[0] & 0x0F) | ((s->tps_raw >> 4) & 0xF0));
        b[2] = (uint8_t)s->tps_raw;
        break;
    case HIL_COMMANDED:
        b[0] = (uint8_t)((b[0] & 0x0F) | (s->commanded_raw & 0xF0));
        b[2] = (uint8_t)((b[2] & 0x0F) | ((s->commanded_raw & 0x0F) << 4));
        break;
    case HIL_FRONT_SPEED:
        b[0] = (uint8_t)((b[0] & 0x0F) | ((s->front_speed_raw >> 8) & 0xF0));
        b[2] = (uint8_t)((b[2] & 0x0F) | ((s->front_speed_raw >> 4) & 0xF0));
        b[6] = (uint8_t)((b[6] & 0x0F) | (s->front_speed_raw & 0xF0));
        b[3] = (uint8_t)((b[3] & 0xF0) | (s->front_speed_raw & 0x0F));
        break;
    case HIL_DASH_PWR:
        b[1] = (uint8_t)(s->dash_pwr - 1);
        break;
    }
}

static char *next_token(char **cursor) {
    char *start = *cursor;
    while (*start == ' ' || *start == '\t') ++start;
    if (*start == '\0') {
        *cursor = start;
        return NULL;
    }
    char *end = start;
    while (*end && *end != ' ' && *end != '\t') ++end;
    if (*end) *end++ = '\0';
    *cursor = end;
    return start;
}

static bool read_uint(char **cursor, uint32_t limit, uint32_t *value) {
    const char *token = next_token(cursor);
    if (!token || *token < '0' || *token > '9') return false;
    errno = 0;
    char *end;
    unsigned long number = strtoul(token, &end, 10);
    if (errno || *end || number > limit) return false;
    *value = (uint32_t)number;
    return true;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool read_frame(const char *token, unsigned index, hil_frame_config_t *frame) {
    if (!token || strlen(token) != 18 || token[1] != ':' ||
        token[0] < '0' + hil_frames[index].min_dlc || token[0] > '8') return false;
    frame->dlc = (uint8_t)(token[0] - '0');
    for (unsigned i = 0; i < 8; ++i) {
        int hi = hex_nibble(token[2 + 2 * i]);
        int lo = hex_nibble(token[3 + 2 * i]);
        if (hi < 0 || lo < 0) return false;
        frame->base[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

bool hil_parse_set(char *line, hil_config_t *config) {
    static const uint32_t limits[] = {
        UINT32_MAX, 1, HIL_ALL_FRAMES, UINT16_MAX, 7, 7, 2, 2, 255,
        1, 1, 1, 255, 255, 0x70, UINT16_MAX, UINT16_MAX, UINT16_MAX, 4095, 255, 2,
    };
    uint32_t fields[sizeof(limits) / sizeof(limits[0])];
    char *cursor = line;
    const char *command = next_token(&cursor);
    if (!command || strcmp(command, "SET") != 0) return false;
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        if (!read_uint(&cursor, limits[i], &fields[i])) return false;
    }
    if (fields[7] == 0 || fields[20] == 0 ||
        (fields[14] != 0 && fields[14] != 0x60 && fields[14] != 0x70)) return false;
    hil_config_t next;
    hil_default_config(&next);
    next.sequence = fields[0];
    next.run = fields[1] != 0;
    next.enabled_mask = (uint16_t)fields[2];
    next.signals = (hil_signals_t){
        .rpm_raw = fields[3], .gear = fields[4], .ecu_gear = fields[5],
        .tcs = fields[6], .pwr = fields[7], .rear_pulses = fields[8],
        .starter = fields[9], .first_start = fields[10],
        .coolant_raw = fields[12], .air_raw = fields[13], .neutral_code = fields[14],
        .rear_speed_raw = fields[15], .front_speed_raw = fields[16], .aps_raw = fields[17],
        .tps_raw = fields[18], .commanded_raw = fields[19], .dash_pwr = fields[20],
    };
    const char *token = next_token(&cursor);
    if (token) {
        for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
            if (!read_frame(token, i, &next.frames[i])) return false;
            token = next_token(&cursor);
        }
        if (token) return false;
    }
    *config = next;
    return true;
}

uint32_t hil_due(uint64_t now_us, uint64_t *deadline_us, uint32_t period_us) {
    if (now_us < *deadline_us) return 0;
    uint64_t periods = (now_us - *deadline_us) / period_us + 1;
    *deadline_us += periods * period_us;
    return periods > UINT32_MAX ? UINT32_MAX : (uint32_t)periods;
}
