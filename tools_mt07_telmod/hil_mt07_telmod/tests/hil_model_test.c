#include "hil_model.h"
#include "vehicle_can_decode.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    hil_config_t cfg;
    hil_default_config(&cfg);
    uint8_t bytes[8];
    assert(!cfg.run && cfg.enabled_mask == HIL_ALL_FRAMES);
    hil_encode_frame(&cfg, HIL_ENGINE, bytes);
    const uint8_t captured_engine[7] = {0, 0, 0, 0x04, 0x40, 0, 0x30};
    assert(cfg.frames[HIL_ENGINE].dlc == 7 && memcmp(bytes, captured_engine, 7) == 0);
    hil_encode_frame(&cfg, HIL_NEUTRAL, bytes);
    const uint8_t captured_neutral[8] = {0x80, 0, 0x04, 0x02, 0x40, 0, 0x60, 0};
    assert(cfg.frames[HIL_NEUTRAL].dlc == 8 && memcmp(bytes, captured_neutral, 8) == 0);

    char command[] = "SET 42 1 511 15360 7 3 1 2 32 1 1 1 192 88 112 8750 8700 15836 1155 72 1 "
                     "7:AAAAAAAAAAAAAAAA 8:AAAAAAAAAAAAAAAA 2:AAAAAAAAAAAAAAAA "
                     "8:AAAAAAAAAAAAAAAA 4:AAAAAAAAAAAAAAAA 8:AAAAAAAAAAAAAAAA "
                     "3:AAAAAAAAAAAAAAAA 7:AAAAAAAAAAAAAAAA 2:AAAAAAAAAAAAAAAA";
    assert(hil_parse_set(command, &cfg) && cfg.sequence == 42 && cfg.run);
    vehicle_can_sample_t decoded = {0};
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        hil_encode_frame(&cfg, (hil_frame_index_t)i, bytes);
        bool accepted = vehicle_can_decode(&decoded, hil_frames[i].id, bytes, cfg.frames[i].dlc, 1234);
        assert(accepted == (i != HIL_383_TEMPLATE));
        if (i == HIL_383_TEMPLATE) assert(memcmp(bytes, cfg.frames[i].base, 8) == 0);
        if (i == HIL_ENGINE) {
            assert((bytes[4] & 0x38) == (0xAA & 0x38));
            assert((bytes[6] & 0x7F) == (0xAA & 0x7F));
        }
        if (i == HIL_REAR_SPEED) {
            assert((bytes[0] & 0x0F) == 0x0A && (bytes[1] & 0xF0) == 0xA0);
        }
    }
    assert(decoded.rpm == 6000 && decoded.gear == 7 && decoded.ecu_gear == 3 && decoded.tcs == 1);
    assert(decoded.pwr == 1 && decoded.pwr_dash == 0 && decoded.rear_pulses == 32);
    assert(decoded.starter && decoded.first_start && decoded.neutral);
    assert(decoded.water_temp == 192 && decoded.air_temp == 88);
    assert(decoded.rear_speed == 8750 && decoded.front_speed == 8700);
    assert(decoded.aps == 15836 && decoded.tps == 1155 && decoded.commanded_tps == 72);
    assert(vehicle_fresh_mask(&decoded, 1234) == 0x7fb);

    hil_config_t before = cfg;
    char invalid[] = "SET 43 1 512 0 0 0 0 1 0 0 0 0 80 80 0 0 0 0 0 0 1";
    assert(!hil_parse_set(invalid, &cfg) && memcmp(&cfg, &before, sizeof(cfg)) == 0);
    char truncated[] = "SET 43 1 511 0 0 0 0 1 0 0 0 0 80 80 0 0 0 0 0 0 1 6:0000000000000000";
    assert(!hil_parse_set(truncated, &cfg));

    char invalid_tcs[] = "SET 43 1 511 0 0 0 3 1 0 0 0 0 80 80 0 0 0 0 0 0 1";
    char invalid_pwr[] = "SET 43 1 511 0 0 0 2 3 0 0 0 0 80 80 0 0 0 0 0 0 1";
    char invalid_dash_pwr[] = "SET 43 1 511 0 0 0 2 1 0 0 0 0 80 80 0 0 0 0 0 0 3";
    char zero_pwr[] = "SET 43 1 511 0 0 0 0 0 0 0 0 0 80 80 0 0 0 0 0 0 1";
    assert(!hil_parse_set(invalid_tcs, &cfg));
    assert(!hil_parse_set(invalid_pwr, &cfg));
    assert(!hil_parse_set(invalid_dash_pwr, &cfg));
    assert(!hil_parse_set(zero_pwr, &cfg));
    assert(memcmp(&cfg, &before, sizeof(cfg)) == 0);
    for (unsigned tcs = 0; tcs <= 2; ++tcs) {
        for (unsigned pwr = 1; pwr <= 2; ++pwr) {
            char valid[128];
            snprintf(valid, sizeof(valid), "SET 44 1 511 0 0 0 %u %u 0 0 0 0 80 80 0 0 0 0 0 0 %u", tcs, pwr, pwr);
            assert(hil_parse_set(valid, &cfg));
            assert(cfg.signals.tcs == tcs && cfg.signals.pwr == pwr && cfg.signals.dash_pwr == pwr);
        }
    }

    uint64_t deadlines[HIL_FRAME_COUNT] = {0};
    unsigned counts[HIL_FRAME_COUNT] = {0};
    for (uint64_t time = 0; time < 1000000; time += 10000) {
        for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
            uint32_t due = hil_due(time, &deadlines[i], hil_frames[i].period_ms * 1000);
            assert(due <= 1);
            counts[i] += due;
        }
    }
    const unsigned expected[] = {100, 10, 1, 100, 20, 20, 20, 10, 2};
    unsigned total = 0;
    for (unsigned i = 0; i < HIL_FRAME_COUNT; ++i) {
        assert(counts[i] == expected[i]);
        total += counts[i];
    }
    assert(total == 283);
    uint64_t deadline = 10000;
    assert(hil_due(35000, &deadline, 10000) == 3 && deadline == 40000);
    puts("Eight decoded CAN IDs and the raw 0x383 template verified; 283 frames/s; invalid commands rejected.");
    return 0;
}
