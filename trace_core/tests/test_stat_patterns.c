#include "stat_patterns.h"
#include <assert.h>
#include <stdio.h>

static void check_button(uint32_t start) {
    func_button_t b = {0};
    assert(func_update(&b, true, start, 30, true) == FUNC_NONE);
    assert(func_update(&b, false, start+10, 30, true) == FUNC_NONE);
    assert(func_update(&b, true, start+20, 30, true) == FUNC_NONE);
    assert(func_update(&b, true, start+50, 30, true) == FUNC_NONE);
    assert(func_update(&b, false, start+100, 30, true) == FUNC_NONE);
    assert(func_update(&b, false, start+130, 30, true) == FUNC_TARE);
    assert(func_update(&b, false, start+150, 30, true) == FUNC_NONE);

    assert(func_update(&b, true, start+200, 30, true) == FUNC_NONE);
    assert(func_update(&b, true, start+230, 30, true) == FUNC_NONE);
    assert(func_update(&b, true, start+3199, 30, true) == FUNC_NONE);
    assert(func_update(&b, true, start+3200, 30, true) == FUNC_DIAG);
    assert(func_update(&b, true, start+4200, 30, true) == FUNC_NONE);
    assert(func_update(&b, false, start+4300, 30, true) == FUNC_NONE);
    assert(func_update(&b, false, start+4330, 30, true) == FUNC_NONE);

    for (unsigned enabled = 0; enabled <= 1; ++enabled) {
        b = (func_button_t){0};
        func_update(&b, true, start, 30, enabled);
        func_update(&b, true, start+30, 30, enabled);
        func_update(&b, false, start+3000, 30, enabled);
        assert(func_update(&b, false, start+3030, 30, enabled) ==
               (enabled ? FUNC_DIAG : FUNC_TARE));
    }
}

static unsigned diagnostic_flashes(unsigned mask) {
    bool on, last = false;
    unsigned flashes = 0;
    for (unsigned t = 0; stat_diagnostic(mask, t, &on); t += 10) {
        assert(t < 20000);
        if (on && !last) ++flashes;
        last = on;
    }
    return flashes;
}

int main(void) {
    check_button(0);
    check_button(UINT32_MAX-40);
    for (unsigned count = 1; count <= 3; ++count) {
        unsigned lit = 0;
        for (unsigned t = 0; t < 2000; ++t)
            lit += stat_heartbeat(t, count >= 2, count == 3);
        assert(lit == count * 100);
    }
    assert(!stat_success(0) && stat_success(200) && stat_success(450));
    assert(stat_success(700) && !stat_success(950));
    for (unsigned code = 1; code <= 7; ++code)
        assert(diagnostic_flashes(1u << (code-1)) == code);
    assert(diagnostic_flashes(STAT_NO_CAN | STAT_NO_FIX | STAT_IMU_GAP) == 14);
    assert(diagnostic_flashes(0) == 1);
    puts("STAT patterns and FUNC checks passed");
}
