package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.View;

import java.util.Locale;
import java.util.Objects;

/** CAN cockpit shared by live telemetry and recorded rides. */
final class VehicleGauges extends View {
    static final int HEIGHT_DP = 350;
    private static final int TEXT = 0xffeff8ff, MUTED = 0xffa4bccf, TRACK = 0xff354b5b;
    private static final int CYAN = 0xff79d8f6, GREEN = 0xff67e2be, RED = 0xffff716e;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float density;
    private Telemetry.Vehicle vehicle;
    private Telemetry.Engine engine;
    private Double decel;
    private final Telemetry.DecelerationWindow deceleration = new Telemetry.DecelerationWindow();

    VehicleGauges(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
    }

    void show(Telemetry.Vehicle next, Telemetry.Engine nextEngine) {
        show(next, nextEngine, deceleration.update(next));
    }

    void show(Telemetry.Vehicle next, Telemetry.Engine nextEngine, Double decelReading) {
        if (Objects.equals(vehicle, next) && Objects.equals(engine, nextEngine) && Objects.equals(decel, decelReading)) return;
        vehicle = next;
        engine = nextEngine;
        decel = decelReading;
        invalidate();
    }

    Double decelReading() { return decel; }

    private boolean has(int signal) { return vehicle != null && vehicle.has(signal); }
    private String value(int signal, double value, String format) {
        return has(signal) ? String.format(Locale.ROOT, format, value) : "—";
    }
    private String integer(int signal, int value) { return has(signal) ? Integer.toString(value) : "—"; }
    private void text(Canvas c, String value, float x, float y, float size, int color, boolean bold, Paint.Align align) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(color);
        paint.setTypeface(bold ? Typeface.create("sans-serif-medium", Typeface.NORMAL) : Typeface.DEFAULT);
        paint.setTextSize(size);
        paint.setTextAlign(align);
        c.drawText(value, x, y, paint);
    }
    private void metric(Canvas c, String name, String value, float x, float y, int color) {
        text(c, name, x, y, 11, MUTED, false, Paint.Align.CENTER);
        text(c, value, x, y + 23, 21, color, true, Paint.Align.CENTER);
    }
    private void bar(Canvas c, String name, double value, boolean valid, float y, float w, int color) {
        text(c, name, 0, y, 13, MUTED, false, Paint.Align.LEFT);
        text(c, valid ? String.format(Locale.ROOT, "%.1f%%", value) : "—", w, y, 14, TEXT, true, Paint.Align.RIGHT);
        paint.setColor(TRACK);
        c.drawRoundRect(new RectF(0, y + 7, w, y + 15), 4, 4, paint);
        if (valid) {
            paint.setColor(color);
            c.drawRoundRect(new RectF(0, y + 7, (float)(w * Math.max(0, Math.min(1, value / 100))), y + 15), 4, 4, paint);
        }
    }

    private void decelMeter(Canvas c, float x) {
        text(c, vehicle != null && Boolean.TRUE.equals(vehicle.virtualBrake()) ? "BRAKE" : "DECEL", x, 13, 11, MUTED, false, Paint.Align.CENTER);
        for (int i = 0; i < 12; i++) {
            float y = 69 - 4 * i;
            paint.setColor(decel != null && decel >= i + 0.5 ? CYAN : TRACK);
            c.drawRoundRect(new RectF(x - 24, y, x - 12, y + 3), 1, 1, paint);
        }
        text(c, decel == null ? "—" : String.format(Locale.ROOT, "%.1f", decel), x - 5, 46, 16, TEXT, true, Paint.Align.LEFT);
        text(c, "m/s²", x - 5, 61, 10, MUTED, false, Paint.Align.LEFT);
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w = getWidth() / density;
        canvas.save();
        canvas.scale(density, density);
        Telemetry.Vehicle v = vehicle == null ? new Telemetry.Vehicle(0,0,0,0,0,0,0,0,0,0,0,0) : vehicle;
        String ecu = has(0) ? (v.ecuGear() == 0 ? "N" : v.ecuGear() == 7 ? "↔" : Integer.toString(v.ecuGear())) : "—";
        String pwr = has(0) ? Integer.toString(v.pwr()) : integer(10, v.pwrDash());
        metric(canvas, "ECU GEAR", ecu, w / 8, 13, TEXT);
        metric(canvas, "TCS", integer(0, v.tcs()), 3 * w / 8, 13, TEXT);
        metric(canvas, "PWR", pwr, 5 * w / 8, 13, TEXT);
        decelMeter(canvas, 7 * w / 8);
        metric(canvas, "FRONT km/h", value(9, v.frontKmh(), "%.1f"), w / 4, 87, CYAN);
        metric(canvas, "REAR km/h", value(5, v.rearKmh(), "%.1f"), 3 * w / 4, 87, CYAN);
        bar(canvas, "THROTTLE GRIP", v.aps(), has(6), 135, w, CYAN);
        bar(canvas, "THROTTLE VALVE", v.tps(), has(7), 175, w, GREEN);
        bar(canvas, "COMMANDED VALVE", v.commandedTps(), has(8), 215, w, CYAN);
        metric(canvas, "COOLANT °C", value(3, v.water(), "%.1f"), w / 6, 256, TEXT);
        metric(canvas, "AIR °C", value(3, v.air(), "%.1f"), w / 2, 256, TEXT);
        metric(canvas, "REAR PULSES", integer(0, v.rearPulses()), 5 * w / 6, 256, TEXT);
        String starter = has(0) ? v.starter() ? "active" : "idle" : "—";
        String first = has(1) ? v.firstStart() ? "yes" : "no" : "—";
        text(canvas, "Starter: " + starter + "  ·  First start: " + first, 0, 310, 12, MUTED, false, Paint.Align.LEFT);
        boolean engineOff = engine != null && engine.valid() && engine.rpm() == 0;
        String neutral = engineOff && has(4) ? v.neutral() ? "N" : "in gear" : "—";
        text(canvas, "Neutral switch: " + neutral + "  ·  PWR dash: " + integer(10, v.pwrDash()),
                0, 330, 12, MUTED, false, Paint.Align.LEFT);
        canvas.restore();
    }
}
