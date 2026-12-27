#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <mmsystem.h>

#include "live_ekf_sim.h"

#include <math.h>
#include <wchar.h>

enum {
    HISTORY_COUNT = 15000 / LIVE_STEP_MS + 1,
    PANEL_X = 20,
    PANEL_TOP = 68,
    PANEL_WIDTH = 272,
    FIRST_SLIDER_Y = 108,
    SLIDER_SPACING = 45,
    FIRST_SLIDER_ID = 100,
    GPS_ID = 200,
    BUMP_ID,
    RESET_ID,
    RATE_ID,
    WHEELIE_ID,
};

static const COLORREF background = RGB(14, 21, 31);
static const COLORREF panel = RGB(24, 35, 49);
static const COLORREF grid = RGB(49, 65, 81);
static const COLORREF text_color = RGB(235, 242, 249);
static const COLORREF muted = RGB(169, 186, 204);
static const COLORREF truth_color = RGB(88, 224, 193);
static const COLORREF estimate_color = RGB(255, 195, 115);
static const COLORREF error_color = RGB(161, 182, 255);
static const COLORREF bias_color = RGB(208, 173, 255);

enum slider_axis { ROLL_TARGET, SPEED_TARGET, LONG_ACCEL, BIAS_X, BIAS_Y,
                   VIBRATION, LATENCY, SLIDER_COUNT };
static const struct {
    const wchar_t *label;
    const wchar_t *format;
    int minimum, maximum, initial;
    float divisor;
} slider_spec[SLIDER_COUNT] = {
    {L"Target roll", L"%+.0f\u00b0", -50, 50, 0, 1},
    {L"Cruise speed", L"%.0f km/h", 0, 180, 0, 1},
    {L"Accel / brake override", L"%+.1f m/s\u00b2", -80, 60, 0, 10},
    {L"Gyro X bias drift", L"%+.2f \u00b0/s\u00b2", -30, 30, 0, 100},
    {L"Gyro Y bias drift", L"%+.2f \u00b0/s\u00b2", -30, 30, 0, 100},
    {L"Engine vibration", L"%.0f%%", 0, 100, 0, 1},
    {L"GPS latency", L"%.0f ms", 0, LIVE_MAX_GPS_LATENCY_MS, 120, 1},
};

typedef struct {
    unsigned next, count;
    live_sample_t samples[HISTORY_COUNT];
} history_t;

typedef struct {
    live_sim_t sim;
    live_controls_t controls;
    history_t history;
    double hz;
    unsigned missed;
    bool clock_failed;
} engine_t;

typedef struct {
    CRITICAL_SECTION lock;
    HANDLE stop, timer, worker;
    bool legacy_timer;
    HWND slider[SLIDER_COUNT], button[4], rate;
    int value[SLIDER_COUNT];
    bool dropout;
    UINT dpi;
    HBRUSH panel_brush;
    HFONT heading, label, small, control_font;
    HDC buffer;
    HBITMAP bitmap;
    HGDIOBJ original_bitmap;
    int buffer_width, buffer_height;
    engine_t engine;
} app_t;

static app_t app;
/* The window thread takes a short snapshot so GDI never blocks the EKF worker. */
static history_t plot_history;

static int px(int logical) {
    return MulDiv(logical, app.dpi, 96);
}

static LONGLONG counter(void) {
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

static DWORD WINAPI run_engine(LPVOID context) {
    (void)context;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    const LONGLONG period = frequency.QuadPart * LIVE_STEP_MS / 1000;
    LONGLONG report_start = counter();
    LONGLONG next = report_start + period;
    unsigned updates = 0;
    const HANDLE handles[] = {app.stop, app.timer};
    for (;;) {
        const LONGLONG remaining = next - counter();
        const LARGE_INTEGER due = {
            .QuadPart = remaining > 0 ? -(remaining * 10000000 / frequency.QuadPart + 1) : -1,
        };
        if (!SetWaitableTimer(app.timer, &due, 0, NULL, NULL, FALSE)) {
            break;
        }
        const DWORD signal = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (signal == WAIT_OBJECT_0) {
            return 0;
        }
        if (signal != WAIT_OBJECT_0 + 1) {
            break;
        }

        const LONGLONG now = counter();
        if (now < next) {
            continue;
        }
        const unsigned periods = 1u + (unsigned)((now - next) / period);
        /* Catch up on short scheduling delays without replaying a long suspend. */
        const unsigned steps = min(periods, 4u);
        next += period * periods;
        updates += steps;
        EnterCriticalSection(&app.lock);
        engine_t *engine = &app.engine;
        history_t *history = &engine->history;
        for (unsigned step = 0; step < steps; ++step) {
            history->samples[history->next] = live_sim_step(&engine->sim, &engine->controls);
            engine->controls.bump = false;
            engine->controls.wheelie = false;
            engine->controls.reset = false;
            history->next = (history->next + 1) % HISTORY_COUNT;
            if (history->count < HISTORY_COUNT) {
                ++history->count;
            }
        }
        engine->missed += periods - steps;
        if (now - report_start >= frequency.QuadPart) {
            engine->hz = (double)updates * frequency.QuadPart / (now - report_start);
            report_start = now;
            updates = 0;
        }
        LeaveCriticalSection(&app.lock);
    }

    EnterCriticalSection(&app.lock);
    app.engine.clock_failed = true;
    LeaveCriticalSection(&app.lock);
    return 1;
}

static void publish_controls(void) {
    float values[SLIDER_COUNT];
    for (unsigned i = 0; i < SLIDER_COUNT; ++i) {
        values[i] = app.value[i] / slider_spec[i].divisor;
    }
    EnterCriticalSection(&app.lock);
    live_controls_t *controls = &app.engine.controls;
    controls->target_roll_deg = values[ROLL_TARGET];
    controls->target_speed_kmh = values[SPEED_TARGET];
    controls->longitudinal_m_s2 = values[LONG_ACCEL];
    controls->bias_drift_deg_s2[0] = values[BIAS_X];
    controls->bias_drift_deg_s2[1] = values[BIAS_Y];
    controls->vibration = values[VIBRATION] / 100.0f;
    controls->gps_latency_ms = (uint32_t)values[LATENCY];
    controls->gps_dropout = app.dropout;
    LeaveCriticalSection(&app.lock);
}

static void fill(HDC dc, int left, int top, int right, int bottom, COLORREF color) {
    const RECT rect = {left, top, right, bottom};
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

static void label(HDC dc, HFONT font, int x, int y, const wchar_t *value, COLORREF color) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    TextOutW(dc, x, y, value, (int)wcslen(value));
}

static void label_right(HDC dc, HFONT font, int x, int y, const wchar_t *value, COLORREF color) {
    const UINT alignment = SetTextAlign(dc, TA_RIGHT | TA_TOP);
    label(dc, font, x, y, value, color);
    SetTextAlign(dc, alignment);
}

static void line(HDC dc, int x1, int y1, int x2, int y2) {
    MoveToEx(dc, x1, y1, NULL);
    LineTo(dc, x2, y2);
}

static void horizon(HDC dc, int cx, int cy, int r, float roll, float pitch,
                    bool valid, COLORREF accent) {
    HRGN aperture = CreateEllipticRgn(px(cx - r), px(cy - r), px(cx + r), px(cy + r));
    const int saved = SaveDC(dc);
    SelectClipRgn(dc, aperture);
    fill(dc, cx - r, cy - r, cx + r, cy + r, valid ? RGB(37, 83, 115) : RGB(34, 47, 62));
    if (valid) {
        const float angle = -roll * 0.01745329252f;
        const float sine = sinf(angle), cosine = cosf(angle);
        const int offset = (int)lroundf(fmaxf(-r, fminf(r, pitch * 2.2f)));
        const POINT plane[] = {{-3*r, offset}, {3*r, offset}, {3*r, 3*r}, {-3*r, 3*r}};
        POINT tilted[4];
        for (unsigned i = 0; i < 4; ++i) {
            tilted[i].x = cx + lroundf(cosine * plane[i].x - sine * plane[i].y);
            tilted[i].y = cy + lroundf(sine * plane[i].x + cosine * plane[i].y);
        }
        HBRUSH ground = CreateSolidBrush(RGB(105, 72, 53));
        SelectObject(dc, ground);
        SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, tilted, 4);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        DeleteObject(ground);
        HPEN horizon_pen = CreatePen(PS_SOLID, 2, RGB(205, 221, 229));
        SelectObject(dc, horizon_pen);
        line(dc, tilted[0].x, tilted[0].y, tilted[1].x, tilted[1].y);
        SelectObject(dc, GetStockObject(NULL_PEN));
        DeleteObject(horizon_pen);
    }
    RestoreDC(dc, saved);
    DeleteObject(aperture);

    HPEN pen = CreatePen(PS_SOLID, 2, accent);
    HGDIOBJ previous_pen = SelectObject(dc, pen);
    HGDIOBJ previous_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    line(dc, cx - r / 2, cy, cx - 9, cy);
    line(dc, cx + 9, cy, cx + r / 2, cy);
    Ellipse(dc, cx - 3, cy - 3, cx + 4, cy + 4);
    for (int degrees = -45; degrees <= 45; degrees += 15) {
        const float tick = degrees * 0.01745329252f;
        line(dc, cx + lroundf(r * sinf(tick)), cy - lroundf(r * cosf(tick)),
             cx + lroundf((r - 5) * sinf(tick)), cy - lroundf((r - 5) * cosf(tick)));
    }
    SelectObject(dc, previous_brush);
    SelectObject(dc, previous_pen);
    DeleteObject(pen);
}

static void gauge(HDC dc, RECT card, const wchar_t *title, float roll, float pitch,
                  bool valid, COLORREF accent) {
    wchar_t value[40], sub[48];
    fill(dc, card.left, card.top, card.right, card.bottom, panel);
    label(dc, app.label, card.left + 16, card.top + 13, title, muted);
    const int radius = (card.bottom - card.top - 50) / 2;
    horizon(dc, card.left + radius + 16, card.top + radius + 38, radius, roll, pitch,
            valid, accent);
    if (valid) {
        swprintf(value, 40, L"%+.1f\u00b0", (double)roll);
        swprintf(sub, 48, L"Pitch %+.1f\u00b0", (double)pitch);
    } else {
        wcscpy(value, L"\u2014");
        wcscpy(sub, L"Waiting for quiet samples");
    }
    const int x = card.left + 2 * radius + 32;
    label(dc, app.heading, x, card.top + 60, value, accent);
    label(dc, app.small, x, card.top + 101, sub, muted);
}

typedef enum { TRACE_TRUE, TRACE_EKF, TRACE_ERROR, TRACE_BIAS, TRACE_GPS, TRACE_HOLD } trace_t;

static const live_sample_t *sample_at(unsigned i) {
    const unsigned oldest = (plot_history.next + HISTORY_COUNT - plot_history.count) % HISTORY_COUNT;
    return &plot_history.samples[(oldest + i) % HISTORY_COUNT];
}

static float trace_value(const live_sample_t *sample, trace_t trace) {
    switch (trace) {
    case TRACE_TRUE: return sample->true_roll_deg;
    case TRACE_EKF: return sample->valid ? sample->roll_deg : NAN;
    case TRACE_ERROR: return sample->valid ? sample->roll_deg - sample->true_roll_deg : NAN;
    case TRACE_BIAS: return sample->valid ? sample->bias_x_deg_s : NAN;
    case TRACE_GPS: return sample->gps_aided ? 1.0f : -1.0f;
    case TRACE_HOLD: return sample->dynamic_hold ? 1.0f : -1.0f;
    }
    return NAN;
}

static int sample_x(RECT box, unsigned i) {
    const unsigned elapsed = HISTORY_COUNT - plot_history.count + i;
    return box.left + MulDiv((int)elapsed, box.right - box.left, HISTORY_COUNT - 1);
}

static void draw_trace(HDC dc, RECT box, float scale, trace_t trace, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ previous = SelectObject(dc, pen);
    bool connected = false;
    int last_y = 0;
    for (unsigned i = 0; i < plot_history.count; ++i) {
        const float value = trace_value(sample_at(i), trace);
        if (!isfinite(value)) {
            connected = false;
            continue;
        }
        const int x = sample_x(box, i);
        const int height = box.bottom - box.top;
        const int y = box.top + lroundf((0.5f - 0.5f * value / scale) * height);
        if (connected) {
            if (trace == TRACE_GPS || trace == TRACE_HOLD) {
                LineTo(dc, x, last_y);
            }
            LineTo(dc, x, y);
        } else {
            MoveToEx(dc, x, y, NULL);
        }
        last_y = y;
        connected = true;
    }
    SelectObject(dc, previous);
    DeleteObject(pen);
}

static float plot_peak(trace_t trace) {
    float peak = 0.0f;
    for (unsigned i = 0; i < plot_history.count; ++i) {
        peak = fmaxf(peak, fabsf(trace_value(sample_at(i), trace)));
    }
    return peak;
}

static void draw_axes(HDC dc, RECT box, float scale, unsigned decimals) {
    HPEN pen = CreatePen(PS_SOLID, 1, grid);
    HGDIOBJ previous = SelectObject(dc, pen);
    for (int fraction = 0; fraction <= 3; ++fraction) {
        const int x = box.left + MulDiv(fraction, box.right - box.left, 3);
        line(dc, x, box.top, x, box.bottom);
    }
    for (int i = 0; i <= 2; ++i) {
        const int y = box.top + MulDiv(i, box.bottom - box.top, 2);
        line(dc, box.left, y, box.right, y);
        if (scale > 0) {
            wchar_t value[24];
            swprintf(value, 24, L"%.*f", (int)decimals, (double)((1-i) * scale));
            label_right(dc, app.small, box.left - 7, y - 7, value, muted);
        }
    }
    SelectObject(dc, previous);
    DeleteObject(pen);
}

static void plot(HDC dc, RECT card) {
    fill(dc, card.left, card.top, card.right, card.bottom, panel);
    label(dc, app.label, card.left + 15, card.top + 11, L"Last 15 seconds", text_color);
    label_right(dc, app.small, card.right - 15, card.top + 13, L"True roll", truth_color);
    label_right(dc, app.small, card.right - 91, card.top + 13, L"EKF roll", estimate_color);
    label_right(dc, app.small, card.right - 163, card.top + 13, L"Road bump", muted);

    const int top = card.top + 54;
    const int bottom = card.bottom - 34;
    const int available = bottom - top - 69;
    RECT roll = {card.left + 52, top, card.right - 22, top + available * 40 / 100};
    RECT error = {roll.left, roll.bottom + 25, roll.right, roll.bottom + 25 + available * 22 / 100};
    RECT status = {roll.left, error.bottom + 20, roll.right, error.bottom + 20 + available * 17 / 100};
    RECT bias = {roll.left, status.bottom + 24, roll.right, bottom};

    const float roll_scale = fmaxf(55.0f, ceilf(plot_peak(TRACE_EKF) / 10.0f) * 10.0f);
    const float error_scale = fmaxf(2.0f, ceilf(plot_peak(TRACE_ERROR)));
    const float bias_scale = fmaxf(0.25f, ceilf(plot_peak(TRACE_BIAS) * 4.0f) / 4.0f);
    label(dc, app.small, roll.left, roll.top - 17, L"Roll (\u00b0)", muted);
    label(dc, app.small, error.left, error.top - 17, L"Roll error (\u00b0)", error_color);
    label(dc, app.small, bias.left, bias.top - 17, L"Estimated gyro bias X (\u00b0/s)", bias_color);
    draw_axes(dc, roll, roll_scale, 0);
    draw_axes(dc, error, error_scale, 0);
    draw_axes(dc, status, 0.0f, 0);
    draw_axes(dc, bias, bias_scale, 2);

    HPEN marker = CreatePen(PS_DOT, 1, muted);
    HGDIOBJ previous = SelectObject(dc, marker);
    for (unsigned i = 0; i < plot_history.count; ++i) {
        if (sample_at(i)->bump) {
            const int x = sample_x(roll, i);
            line(dc, x, roll.top, x, roll.bottom);
        }
    }
    SelectObject(dc, previous);
    DeleteObject(marker);

    draw_trace(dc, roll, roll_scale, TRACE_TRUE, truth_color);
    draw_trace(dc, roll, roll_scale, TRACE_EKF, estimate_color);
    draw_trace(dc, error, error_scale, TRACE_ERROR, error_color);
    draw_trace(dc, bias, bias_scale, TRACE_BIAS, bias_color);
    const int mid = (status.top + status.bottom) / 2;
    const RECT gps_lane = {status.left, status.top + 2, status.right, mid - 1};
    const RECT hold_lane = {status.left, mid + 1, status.right, status.bottom - 2};
    draw_trace(dc, gps_lane, 1.35f, TRACE_GPS, truth_color);
    draw_trace(dc, hold_lane, 1.35f, TRACE_HOLD, estimate_color);
    label_right(dc, app.small, status.left - 7, gps_lane.top - 2, L"GPS aid", truth_color);
    label_right(dc, app.small, status.left - 7, hold_lane.top - 2, L"Hold", estimate_color);
    label(dc, app.small, roll.left, bottom + 8, L"\u221215 s", muted);
    label_right(dc, app.small, roll.left + (roll.right - roll.left) / 3 + 14, bottom + 8, L"\u221210 s", muted);
    label_right(dc, app.small, roll.left + 2 * (roll.right - roll.left) / 3 + 11, bottom + 8, L"\u22125 s", muted);
    label_right(dc, app.small, roll.right, bottom + 8, L"Now", muted);
}

static void draw_frame(HDC dc, int width_px, int height_px) {
    EnterCriticalSection(&app.lock);
    plot_history = app.engine.history;
    LeaveCriticalSection(&app.lock);
    const live_sample_t sample = plot_history.count ? *sample_at(plot_history.count - 1) :
        (live_sample_t){0};
    const int width = MulDiv(width_px, 96, app.dpi);
    const int height = MulDiv(height_px, 96, app.dpi);
    const int saved = SaveDC(dc);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, 96, 96, NULL);
    SetViewportExtEx(dc, app.dpi, app.dpi, NULL);
    SetBkMode(dc, TRANSPARENT);
    fill(dc, 0, 0, width + 1, height + 1, background);
    label(dc, app.heading, PANEL_X, 12, L"Live lean EKF", text_color);
    const int left = PANEL_X + PANEL_WIDTH + 14;
    wchar_t ride[112];
    static const wchar_t *const aiding[] = {L"Initializing", L"Gyro only", L"Gravity aided", L"GPS aided"};
    swprintf(ride, 112, L"%.1f km/h    %+.1f m/s\u00b2    %ls    %ls",
             (double)sample.speed_kmh, (double)sample.longitudinal_m_s2,
             aiding[sample.aiding], app.dropout ? L"GPS dropout" : L"GPS online");
    label(dc, app.label, left, 30, ride, muted);

    fill(dc, PANEL_X, PANEL_TOP, PANEL_X + PANEL_WIDTH, height - 19, panel);
    label(dc, app.label, PANEL_X + 16, PANEL_TOP + 13, L"Input controls", text_color);
    for (unsigned i = 0; i < SLIDER_COUNT; ++i) {
        wchar_t value[48];
        const int y = FIRST_SLIDER_Y + SLIDER_SPACING * (int)i;
        label(dc, app.small, PANEL_X + 16, y, slider_spec[i].label, muted);
        swprintf(value, 48, slider_spec[i].format, (double)app.value[i] / slider_spec[i].divisor);
        label_right(dc, app.small, PANEL_X + PANEL_WIDTH - 16, y, value, text_color);
    }
    label(dc, app.label, PANEL_X + 16, 429, L"Events", text_color);
    label(dc, app.small, PANEL_X + 16, 590, L"Zero accel restores cruise control.", muted);
    label(dc, app.small, PANEL_X + 16, 606, L"Reset needs a quiet initialization window.", muted);

    const int right = width - 20;
    const int middle = (left + right) / 2;
    gauge(dc, (RECT){left, PANEL_TOP, middle - 6, PANEL_TOP + 174}, L"True roll",
          sample.true_roll_deg, sample.true_pitch_deg, true, truth_color);
    gauge(dc, (RECT){middle + 6, PANEL_TOP, right, PANEL_TOP + 174}, L"EKF estimated roll",
          sample.roll_deg, sample.pitch_deg, sample.valid, estimate_color);
    const int wheelie_y = PANEL_TOP + 186;
    fill(dc, left, wheelie_y, right, wheelie_y + 36, panel);
    const lean_wheelie_t *wheelie = &sample.wheelie;
    const bool active = wheelie->wheelie_active;
    label(dc, app.label, left + 15, wheelie_y + 9,
          active ? L"Wheelie active" : L"Wheelie inactive", active ? estimate_color : muted);
    wchar_t event[116];
    swprintf(event, 116, L"Count %u    Peak %.1f\u00b0    %.2f s    %.1f m",
             (unsigned)wheelie->wheelie_count, (double)wheelie->wheelie_peak_pitch_deg,
             wheelie->wheelie_duration_ms * 0.001, (double)wheelie->wheelie_distance_m);
    label(dc, app.label, left + 157, wheelie_y + 9, event, text_color);
    plot(dc, (RECT){left, wheelie_y + 48, right, height - 19});
    RestoreDC(dc, saved);
}

static void refresh_rate(void) {
    double hz;
    unsigned missed;
    bool failed;
    EnterCriticalSection(&app.lock);
    hz = app.engine.hz;
    missed = app.engine.missed;
    failed = app.engine.clock_failed;
    LeaveCriticalSection(&app.lock);
    wchar_t value[72], previous[72];
    if (failed) {
        wcscpy(value, L"Simulation timer failed");
    } else if (hz == 0.0) {
        wcscpy(value, L"Measuring EKF update rate");
    } else {
        swprintf(value, 72, L"%.1f Hz  \u00b7  %u missed ticks", hz, missed);
    }
    GetWindowTextW(app.rate, previous, 72);
    if (wcscmp(value, previous)) {
        SetWindowTextW(app.rate, value);
    }
}

static bool create_controls(HWND parent) {
    const HINSTANCE instance = GetModuleHandleW(NULL);
    for (unsigned i = 0; i < SLIDER_COUNT; ++i) {
        app.slider[i] = CreateWindowExW(0, TRACKBAR_CLASSW, slider_spec[i].label,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS, 0, 0, 0, 0, parent,
            (HMENU)(INT_PTR)(FIRST_SLIDER_ID + i), instance, NULL);
        if (!app.slider[i]) {
            return false;
        }
        app.value[i] = slider_spec[i].initial;
        SendMessageW(app.slider[i], TBM_SETRANGEMIN, FALSE, slider_spec[i].minimum);
        SendMessageW(app.slider[i], TBM_SETRANGEMAX, FALSE, slider_spec[i].maximum);
        SendMessageW(app.slider[i], TBM_SETPOS, TRUE, app.value[i]);
    }
    static const wchar_t *const labels[] = {
        L"Start GPS dropout", L"Trigger 2.5 g road bump", L"Reset filter / zero biases",
        L"Simulate wheelie",
    };
    static const unsigned ids[] = {GPS_ID, BUMP_ID, RESET_ID, WHEELIE_ID};
    for (unsigned i = 0; i < 4; ++i) {
        app.button[i] = CreateWindowExW(0, L"BUTTON", labels[i],
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, parent,
            (HMENU)(INT_PTR)ids[i], instance, NULL);
        if (!app.button[i]) {
            return false;
        }
    }
    app.rate = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT,
        0, 0, 0, 0, parent, (HMENU)(INT_PTR)RATE_ID, instance, NULL);
    if (!app.rate) {
        return false;
    }
    SendMessageW(app.rate, WM_SETFONT, (WPARAM)app.control_font, FALSE);
    publish_controls();
    return true;
}

static void layout_controls(int width_px) {
    for (unsigned i = 0; i < SLIDER_COUNT; ++i) {
        MoveWindow(app.slider[i], px(PANEL_X + 13),
            px(FIRST_SLIDER_Y + SLIDER_SPACING * (int)i + 15),
            px(PANEL_WIDTH - 26), px(22), TRUE);
    }
    for (unsigned i = 0; i < 4; ++i) {
        MoveWindow(app.button[i], px(PANEL_X + 16), px(452 + 33 * (int)i),
                   px(PANEL_WIDTH - 32), px(29), TRUE);
    }
    MoveWindow(app.rate, width_px - px(224), px(11), px(204), px(17), TRUE);
}

static void draw_button(const DRAWITEMSTRUCT *item) {
    const RECT rect = item->rcItem;
    const bool active = item->CtlID == GPS_ID && app.dropout;
    const bool pressed = (item->itemState & ODS_SELECTED) != 0;
    const COLORREF color = pressed ? RGB(57, 78, 101) : RGB(36, 53, 72);
    fill(item->hDC, rect.left, rect.top, rect.right, rect.bottom, color);
    RECT text_rect = rect;
    wchar_t caption[64];
    GetWindowTextW(item->hwndItem, caption, 64);
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, active ? estimate_color : text_color);
    HGDIOBJ original = SelectObject(item->hDC, app.control_font);
    DrawTextW(item->hDC, caption, -1, &text_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(item->hDC, original);
    if (item->itemState & ODS_FOCUS) {
        InflateRect(&text_rect, -px(3), -px(3));
        DrawFocusRect(item->hDC, &text_rect);
    }
}

static void paint(HWND window) {
    PAINTSTRUCT state;
    HDC dc = BeginPaint(window, &state);
    RECT rect;
    GetClientRect(window, &rect);
    const int width = rect.right, height = rect.bottom;
    if (!app.buffer) {
        app.buffer = CreateCompatibleDC(dc);
    }
    if (app.buffer && width > 0 && height > 0 &&
        (width != app.buffer_width || height != app.buffer_height)) {
        HBITMAP replacement = CreateCompatibleBitmap(dc, width, height);
        if (replacement) {
            HGDIOBJ previous = SelectObject(app.buffer, replacement);
            if (app.bitmap) {
                DeleteObject(app.bitmap);
            } else {
                app.original_bitmap = previous;
            }
            app.bitmap = replacement;
            app.buffer_width = width;
            app.buffer_height = height;
        }
    }
    const bool buffered = app.bitmap && width == app.buffer_width && height == app.buffer_height;
    draw_frame(buffered ? app.buffer : dc, width, height);
    if (buffered) {
        BitBlt(dc, 0, 0, width, height, app.buffer, 0, 0, SRCCOPY);
    }
    EndPaint(window, &state);
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        return create_controls(window) && SetTimer(window, 1, 33, NULL) ? 0 : -1;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) {
            layout_controls(LOWORD(lparam));
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *limits = (MINMAXINFO *)lparam;
        limits->ptMinTrackSize.x = px(952);
        limits->ptMinTrackSize.y = px(686);
        return 0;
    }
    case WM_HSCROLL:
        for (unsigned i = 0; i < SLIDER_COUNT; ++i) {
            if ((HWND)lparam == app.slider[i]) {
                app.value[i] = (int)SendMessageW(app.slider[i], TBM_GETPOS, 0, 0);
                publish_controls();
                InvalidateRect(window, NULL, FALSE);
                return 0;
            }
        }
        break;
    case WM_COMMAND:
        if (HIWORD(wparam) == BN_CLICKED) {
            switch (LOWORD(wparam)) {
            case GPS_ID:
                app.dropout = !app.dropout;
                publish_controls();
                SetWindowTextW(app.button[0], app.dropout ? L"Restore GPS reception" : L"Start GPS dropout");
                InvalidateRect(app.button[0], NULL, FALSE);
                return 0;
            case BUMP_ID:
            case RESET_ID:
            case WHEELIE_ID:
                EnterCriticalSection(&app.lock);
                if (LOWORD(wparam) == BUMP_ID) {
                    app.engine.controls.bump = true;
                } else if (LOWORD(wparam) == WHEELIE_ID) {
                    app.engine.controls.wheelie = true;
                } else {
                    app.engine.controls.reset = true;
                }
                LeaveCriticalSection(&app.lock);
                return 0;
            }
        }
        break;
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wparam, muted);
        if ((HWND)lparam == app.rate) {
            SetBkColor((HDC)wparam, background);
            SetDCBrushColor((HDC)wparam, background);
            return (LRESULT)GetStockObject(DC_BRUSH);
        }
        SetBkColor((HDC)wparam, panel);
        return (LRESULT)app.panel_brush;
    case WM_DRAWITEM:
        draw_button((const DRAWITEMSTRUCT *)lparam);
        return TRUE;
    case WM_TIMER:
        refresh_rate();
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_PRINTCLIENT: {
        RECT rect;
        GetClientRect(window, &rect);
        draw_frame((HDC)wparam, rect.right, rect.bottom);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(window, 1);
        SetEvent(app.stop);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static HFONT make_font(int height, int weight) {
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, L"Segoe UI");
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show) {
    (void)previous;
    (void)command;
    SetProcessDPIAware();
    HDC screen = GetDC(NULL);
    app.dpi = screen ? (UINT)GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen) {
        ReleaseDC(NULL, screen);
    }
    const INITCOMMONCONTROLSEX common = {sizeof(common), ICC_BAR_CLASSES};
    InitCommonControlsEx(&common);
    InitializeCriticalSection(&app.lock);
    app.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    app.timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!app.timer) {
        app.timer = CreateWaitableTimerW(NULL, FALSE, NULL);
        app.legacy_timer = timeBeginPeriod(1) == TIMERR_NOERROR;
    }
    app.panel_brush = CreateSolidBrush(panel);
    app.heading = make_font(28, FW_SEMIBOLD);
    app.label = make_font(15, FW_SEMIBOLD);
    app.small = make_font(12, FW_NORMAL);
    app.control_font = make_font(px(13), FW_SEMIBOLD);

    const WNDCLASSW cls = {
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, IDC_ARROW),
        .hIcon = LoadIconW(NULL, IDI_APPLICATION),
        .lpszClassName = L"MT07LiveEKF",
    };
    HWND window = NULL;
    if (app.stop && app.timer && RegisterClassW(&cls)) {
        RECT desktop = {0, 0, 1280, 900};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &desktop, 0);
        const int available_width = desktop.right - desktop.left;
        const int available_height = desktop.bottom - desktop.top;
        const int width = min(px(1200), available_width);
        const int height = min(px(810), available_height);
        window = CreateWindowExW(0, cls.lpszClassName, L"TurnScope Lab - Live EKF",
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            desktop.left + (available_width - width) / 2,
            desktop.top + (available_height - height) / 2,
            width, height, NULL, NULL, instance, NULL);
    }

    int status_code = 1;
    if (window) {
        app.worker = CreateThread(NULL, 0, run_engine, NULL, 0, NULL);
    }
    if (app.worker) {
        ShowWindow(window, show);
        UpdateWindow(window);
        MSG msg;
        BOOL result;
        while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
            if (!IsDialogMessageW(window, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        status_code = result == 0 ? (int)msg.wParam : 1;
        SetEvent(app.stop);
        WaitForSingleObject(app.worker, INFINITE);
        CloseHandle(app.worker);
    } else {
        MessageBoxW(window, L"Could not start the simulator window or the EKF clock.",
                    L"TurnScope Lab - Live EKF", MB_OK | MB_ICONERROR);
    }
    if (app.bitmap) {
        SelectObject(app.buffer, app.original_bitmap);
        DeleteObject(app.bitmap);
    }
    if (app.buffer) {
        DeleteDC(app.buffer);
    }
    if (app.stop) {
        CloseHandle(app.stop);
    }
    if (app.timer) {
        CloseHandle(app.timer);
    }
    if (app.legacy_timer) {
        timeEndPeriod(1);
    }
    DeleteObject(app.panel_brush);
    DeleteObject(app.heading);
    DeleteObject(app.label);
    DeleteObject(app.small);
    DeleteObject(app.control_font);
    DeleteCriticalSection(&app.lock);
    return status_code;
}
