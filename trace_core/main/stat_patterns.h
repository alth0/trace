#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { FUNC_NONE, FUNC_TARE, FUNC_DIAG } func_action_t;

typedef struct {
    bool raw, down, held;
    uint32_t edge_ms, start_ms;
} func_button_t;

static inline func_action_t func_update(func_button_t *b, bool pressed, uint32_t now,
                                        uint32_t debounce_ms, bool diagnostics) {
    if (pressed != b->raw) {
        b->raw = pressed;
        b->edge_ms = now;
    }
    if (b->raw != b->down && now - b->edge_ms >= debounce_ms) {
        b->down = pressed;
        if (!pressed) {
            if (b->held) return FUNC_NONE;
            // Release can be the first poll at or after the long-press threshold.
            if (diagnostics && b->edge_ms - b->start_ms >= 3000) return FUNC_DIAG;
            return FUNC_TARE;
        }
        b->held = false;
        b->start_ms = b->edge_ms;
    }
    if (diagnostics && b->down && pressed && !b->held && now - b->start_ms >= 3000) {
        b->held = true;
        return FUNC_DIAG;
    }
    return FUNC_NONE;
}

enum {
    STAT_NO_IMU = 1 << 0, STAT_NO_GPS = 1 << 1, STAT_NO_FIX = 1 << 2,
    STAT_NO_CAN = 1 << 3, STAT_NO_BLE = 1 << 4, STAT_NO_EKF = 1 << 5,
    STAT_IMU_GAP = 1 << 6,
};

// Snapshot all faults at button hold. Separate groups with a full second off.
static inline bool stat_diagnostic(unsigned faults, uint32_t elapsed, bool *on) {
    *on = false;
    if (!faults) {
        *on = elapsed >= 400 && elapsed < 1400;
        return elapsed < 2000;
    }
    if (elapsed < 500) return true;
    elapsed -= 500;
    for (unsigned code = 1; code <= 7; ++code) {
        if (!(faults & (1u << (code - 1)))) continue;
        unsigned train = code * 400;
        if (elapsed < train + 1000) {
            *on = elapsed < train && elapsed % 400 < 200;
            return true;
        }
        elapsed -= train + 1000;
    }
    return false;
}

static inline bool stat_heartbeat(uint32_t phase, bool connected, bool full) {
    unsigned count = !connected ? 1 : full ? 3 : 2;
    return phase < count * 250 && phase % 250 < 100;
}

static inline bool stat_success(uint32_t age) {
    // Leave a dark gap after steady calibration before the three flashes.
    return age >= 200 && age < 950 && (age - 200) % 250 < 100;
}
