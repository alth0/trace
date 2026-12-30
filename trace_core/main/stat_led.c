#include "stat_led.h"
#include "stat_patterns.h"
#include "ble_telemetry.h"
#include "engine_can.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "trace_board_io.h"

#ifndef CONFIG_MT07_STAT_DIAGNOSTICS
#define CONFIG_MT07_STAT_DIAGNOSTICS 0
#endif
#ifndef CONFIG_MT07_STAT_CALIBRATION
#define CONFIG_MT07_STAT_CALIBRATION 0
#endif
#ifndef CONFIG_MT07_STAT_FAULT
#define CONFIG_MT07_STAT_FAULT 0
#endif

// Only the status task drives GPIO. Sensor callbacks share short snapshots.
typedef struct {
    uint32_t imu_ms, sample_ms, gps_ms, gap_ms, calibration_ms;
    bool imu_seen, imu_failed, ready, gps_seen, fix, ble_failed, gap_seen;
    stat_calibration_t calibration;
} health_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static health_t health;
static bool tare_pending;
static uint32_t tare_ms;

static uint32_t uptime(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void stat_imu_sample(uint32_t timestamp_ms, bool ready) {
    portENTER_CRITICAL(&lock);
    health.imu_ms = uptime();
    const uint32_t two_periods_ms = (2000u + CONFIG_MT07_IMU_ODR_HZ - 1) / CONFIG_MT07_IMU_ODR_HZ;
    if (health.imu_seen && timestamp_ms - health.sample_ms >= two_periods_ms) {
        health.gap_ms = health.imu_ms;
        health.gap_seen = true;
    }
    health.imu_seen = true;
    health.sample_ms = timestamp_ms;
    health.ready = ready;
    portEXIT_CRITICAL(&lock);
}

void stat_imu_failed(void) {
    portENTER_CRITICAL(&lock);
    health.imu_failed = true;
    portEXIT_CRITICAL(&lock);
}

void stat_gps_sample(bool valid) {
    portENTER_CRITICAL(&lock);
    health.gps_ms = uptime();
    health.gps_seen = true;
    health.fix = valid;
    portEXIT_CRITICAL(&lock);
}

void stat_ble_failed(void) {
    portENTER_CRITICAL(&lock);
    health.ble_failed = true;
    portEXIT_CRITICAL(&lock);
}

void stat_calibration(stat_calibration_t state) {
    portENTER_CRITICAL(&lock);
    health.calibration = state;
    health.calibration_ms = uptime();
    if (state == STAT_SUSPENDED) {
        // Blocking CRT/FOC and sensor restart intentionally interrupt the stream.
        health.imu_seen = false;
        health.ready = false;
    }
    portEXIT_CRITICAL(&lock);
}

bool stat_take_tare(void) {
    portENTER_CRITICAL(&lock);
    bool take = tare_pending && uptime() - tare_ms < 250;
    tare_pending = false;
    portEXIT_CRITICAL(&lock);
    return take;
}

static unsigned diagnostic_mask(const health_t *h, uint32_t now, uint32_t elapsed, bool can) {
    if (h->ble_failed) return STAT_NO_BLE; // Startup stopped before sensor tasks.
    unsigned mask = 0;
    bool stalled = h->imu_seen ? now - h->imu_ms > 250 : elapsed > 5000;
    if (h->calibration == STAT_SUSPENDED) {
        stalled = now - h->calibration_ms > 30000;
    }
    if (h->imu_failed || stalled) mask |= STAT_NO_IMU;
    if (!h->gps_seen || now - h->gps_ms > 2000u / CONFIG_MT07_GPS_UPDATE_RATE_HZ + 500) {
        mask |= STAT_NO_GPS;
    } else if (!h->fix) {
        mask |= STAT_NO_FIX;
    }
    if (!can) mask |= STAT_NO_CAN;
    if (!h->ready && !(mask & STAT_NO_IMU)) mask |= STAT_NO_EKF;
    if (h->gap_seen && now - h->gap_ms < 5000) mask |= STAT_IMU_GAP;
    return mask;
}

static bool normal_pattern(const health_t *h, unsigned mask, uint32_t now, uint32_t elapsed,
                           bool connected) {
    if (h->ble_failed) {
        bool on;
        stat_diagnostic(STAT_NO_BLE, elapsed % 3500, &on);
        return on;
    }
    if (mask & STAT_NO_IMU) return CONFIG_MT07_STAT_FAULT && now % 200 < 100;
    if (CONFIG_MT07_STAT_CALIBRATION) {
        uint32_t age = now - h->calibration_ms;
        if (h->calibration == STAT_CALIBRATING || h->calibration == STAT_SUSPENDED) return true;
        if (h->calibration == STAT_SUCCESS && age < 1400) return stat_success(age);
        if (h->calibration == STAT_REJECTED && age < 3000) return age % 200 >= 100;
    }
#ifdef CONFIG_MT07_STAT_HEARTBEAT
    if (elapsed < 500) return true;
    if (!h->ready) return (elapsed - 500) % 1000 >= 500;
    bool full = !(mask & (STAT_NO_GPS | STAT_NO_FIX | STAT_NO_CAN));
    return stat_heartbeat((elapsed - 500) % CONFIG_MT07_STAT_PERIOD_MS,
                          connected, full);
#else
    return false;
#endif
}

static void run_stat(void *arg) {
    (void)arg;
    func_button_t button = {0};
    uint32_t start = uptime(), diag_start = 0;
    unsigned faults = 0;
    bool diagnosing = false, previous = false;
#ifdef CONFIG_MT07_STAT_BLE_DEBUG
    bool linked = false, checking = false;
    uint32_t link_ms = 0, last_poll = start, max_gap = 0;
    unsigned pulses = 0;
#endif
    for (;;) {
        const uint32_t frame_ms = engine_can_last_frame_ms();
        portENTER_CRITICAL(&lock);
        const health_t h = health;
        portEXIT_CRITICAL(&lock);
        const uint32_t now = uptime();
        const bool connected = ble_telemetry_connected();
#ifdef CONFIG_MT07_STAT_BLE_DEBUG
        if (connected != linked) {
            linked = checking = connected;
            link_ms = now;
            pulses = max_gap = 0;
        }
        if (checking && now - last_poll > max_gap) max_gap = now - last_poll;
        last_poll = now;
#endif
        unsigned mask = diagnostic_mask(&h, now, now - start, frame_ms && now - frame_ms <= 500);
        func_action_t action = func_update(&button, mt07_func_active(), now,
            CONFIG_MT07_BOARD_FUNC_DEBOUNCE_MS, CONFIG_MT07_STAT_DIAGNOSTICS);
        bool calibrating = h.calibration == STAT_CALIBRATING || h.calibration == STAT_SUSPENDED;
        if (calibrating && !(mask & STAT_NO_IMU)) {
            // A steady light tells the rider to keep the bike still.
            diagnosing = false;
        } else if (action == FUNC_DIAG) {
            ESP_LOGI("STAT", "FUNC diagnostics mask=0x%02x", mask);
            faults = mask;
            diag_start = now;
            diagnosing = true;
        } else if (action == FUNC_TARE && h.imu_seen && !(mask & STAT_NO_IMU)) {
            diagnosing = false;
            portENTER_CRITICAL(&lock);
            tare_ms = now;
            tare_pending = true;
            portEXIT_CRITICAL(&lock);
        }

        bool on;
        if (!diagnosing || !stat_diagnostic(faults, now - diag_start, &on)) {
            diagnosing = false;
            on = normal_pattern(&h, mask, now, now - start, connected);
        }
        if (on != previous) {
            if (ESP_ERROR_CHECK_WITHOUT_ABORT(mt07_stat_set(on)) == ESP_OK) {
                previous = on;
#ifdef CONFIG_MT07_STAT_BLE_DEBUG
                if (checking && on) ++pulses;
#endif
            }
        }
#ifdef CONFIG_MT07_STAT_BLE_DEBUG
        // One report per link, after the client has had time to subscribe.
        if (checking && now - link_ms >= 5000) {
            checking = false;
            ESP_LOGI("STAT", "BLE +%u ms, LED starts=%u, max poll gap=%u ms, FUNC=%d, mask=0x%02x",
                     (unsigned)(now - link_ms), pulses, (unsigned)max_gap, button.down, mask);
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : 1);
    }
}

esp_err_t stat_led_start(int core) {
    if (CONFIG_MT07_PIN_STAT < 0 && CONFIG_MT07_PIN_FUNC < 0) return ESP_OK;
    return xTaskCreatePinnedToCore(run_stat, "stat_led", 4096, NULL, 1, NULL, core) == pdPASS
        ? ESP_OK : ESP_ERR_NO_MEM;
}
