"""Compile the production receive loop with deterministic queue and flash doubles."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "main/maintenance.c").read_text()
harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#define ESP_OK 0
#define OTA_WITH_SEQUENTIAL_WRITES 0
#define pdMS_TO_TICKS(x) (x)
#define mt07_stat_set(x) ((void)0)
typedef struct { unsigned size; } esp_partition_t;
typedef struct { char project_name[32], version[32]; } esp_app_desc_t;
typedef unsigned esp_ota_handle_t;
static esp_partition_t slot = {4194304};
static const esp_partition_t *esp_ota_get_next_update_partition(void *p) {return &slot;}
static unsigned step, count, aborted, committed, test, chunk;
static int64_t clock_us;
static int64_t esp_timer_get_time(void) {return clock_us;}
""" + src[src.index("enum { NORMAL"):src.index("static QueueHandle_t")] + """
static int packets;
static uint8_t block[4096];
static unsigned ack_count, override_op;
static void acknowledge(unsigned base, unsigned next) {
    assert(next == base || next == base + 4096);
    ack_count++;
}
""" + src[src.index("static atomic_bool"):src.index("void maintenance_sample")] + r"""
static int esp_ota_begin(const esp_partition_t *s, int mode, unsigned *out) {
    *out = 1;
    return test == 12;
}
static int esp_ota_write(unsigned h, void *b, unsigned n) {
    assert(h && count + n <= 8192);
    count += n;
    return test == 7;
}
static void esp_ota_abort(unsigned h) {aborted++;}
static int esp_ota_end(unsigned h) {return test == 8;}
static int esp_ota_get_partition_description(const esp_partition_t *s, esp_app_desc_t *d) {
    memset(d, 0, sizeof *d); // IDF supplies a complete descriptor including padding.
    strcpy(d->project_name, test == 9 ? "other" : "trace_core");
    strcpy(d->version, test == 10 ? "1" : "2");
    return 0;
}
static int esp_ota_set_boot_partition(const esp_partition_t *s) {
    assert(count == 8192 && (test == 0 || test >= 15));
    committed++;
    return 0;
}
static int xQueueReceive(int q, packet_t *p, int ticks) {
    memset(p, 0, sizeof *p);
    if (!step++) {
        unsigned size = test == 1 ? 4198400 : 8192, target = test == 2 ? 1 : 2;
        p->len = 9;
        p->bytes[0] = override_op ? override_op : (test >= 15 ? 5 : 1);
        memcpy(p->bytes+1, &size, 4);
        memcpy(p->bytes+5, &target, 4);
    } else if (test >= 15 && count < 8192) {
        // One block is 18 commands plus a CRC. Replay block 0 after a lost ACK.
        unsigned index = step - 2;
        unsigned part = index % 19;
        unsigned base = test == 18 && index < 38 ? 0 : count;
        assert(index < 57);
        if (part == 18) {
            unsigned crc = 0xc71c0011u; // CRC-32 of 4096 zero bytes
            if (test == 16 && index == 18) crc ^= 1;
            p->len = 9;
            p->bytes[0] = 7;
            memcpy(p->bytes+1, &base, 4);
            memcpy(p->bytes+5, &crc, 4);
        } else {
            if (test == 17 && index == 6) return 0;
            unsigned pos = base + part * 239;
            p->len = 5 + (part == 17 ? 33 : 239);
            p->bytes[0] = 6;
            memcpy(p->bytes+1, &pos, 4);
        }
    } else if (test == 3) {disconnected = true; return 0;}
    else if (test == 4) {clock_us += 16000000; return 0;}
    else if (test == 5 || test == 6 || count == 8192) {
        p->len = 1;
        p->bytes[0] = test == 5 ? 4 : 3;
    } else {
        unsigned pos = test == 11 ? 1 : test == 13 ? 0 : count;
        p->len = 5 + (8192-count < chunk ? 8192-count : chunk);
        if (test == 14 && p->len < chunk+5) p->len++;
        p->bytes[0] = 2;
        memcpy(p->bytes+1, &pos, 4);
    }
    return 1;
}
""" + src[src.index("static uint32_t block_crc"):src.index("void maintenance_run")] + r"""
int main(void) {
    version = 1;
    for (chunk=15; chunk<=239; chunk+=224) {
        for (test=0; test<=14; ++test) {
            disconnected = false;
            phase = ARMED;
            clock_us = step = count = aborted = committed = written = 0;
            if (receive_image() != (test == 0)) { fprintf(stderr,"case %u chunk %u count %u step %u\n",test,chunk,count,step); return 1; }
            assert(committed == (test == 0));
            assert(aborted == ((test >= 3 && test <= 7) || test == 11 || test >= 13));
        }
    }
    for (test=15; test<=18; ++test) {
        disconnected = false;
        phase = ARMED;
        clock_us = step = count = aborted = committed = written = ack_count = 0;
        if (!receive_image()) return 2;
        assert(ack_count == (test == 15 ? 2 : 3));
        assert(committed == 1 && count == 8192 && !aborted);
    }
    // Image build 2 against an older, equal or newer installed version.
    chunk = 239;
    for (unsigned fast = 0; fast <= 1; ++fast) {
        for (unsigned reinstall = 0; reinstall <= 1; ++reinstall) {
            for (version = 1; version <= 3; ++version) {
                test = fast ? 15 : 0;
                override_op = reinstall ? (fast ? 9 : 8) : (fast ? 5 : 1);
                phase = ARMED;
                clock_us = step = count = aborted = committed = written = ack_count = 0;
                bool allowed = reinstall ? version == 2 : version == 1;
                if (receive_image() != allowed || committed != allowed) return 3;
                if (!allowed && (step != 1 || count)) return 4;
            }
        }
    }
    puts("30 legacy, 4 block and 12 version-policy cases passed");
}
"""
if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        (path / "receiver.c").write_text(harness)
        cc = os.environ.get("CC", "cc")
        args = [cc, "cc"] if Path(cc).stem == "zig" else [cc]
        exe = path / ("test.exe" if os.name == "nt" else "test")
        subprocess.run(args + ["-std=c11", "receiver.c", "-o", str(exe)], cwd=tmp, check=True)
        subprocess.run([exe], cwd=tmp, check=True, timeout=10)
