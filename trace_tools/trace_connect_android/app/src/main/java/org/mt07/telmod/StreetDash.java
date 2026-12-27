package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.view.View;

import java.util.Locale;
import java.util.Objects;

/** Compact Street cockpit, used for both live telemetry and playback. */
final class StreetDash extends View {
    private static final float WIDTH = 360, HEIGHT = 222;
    private static final int PANEL = 0xff08141b, TILE = 0xff142630, TRACK = 0xff28404d;
    private static final int WHITE = 0xfff2fafc, MUTED = 0xff8baab8, CYAN = 0xff53e4d9;
    private static final int GREEN = 0xff68f3a3, RED = 0xffff5d62, RED_TRACK = 0xff65333d;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path segment = new Path();
    private final Typeface medium = Typeface.create("sans-serif-medium", Typeface.NORMAL);

    private record Reading(Integer rpm, Integer gear, Double speed, String speedSource,
                           Double coolant, Double air, Integer power, Integer tcs, Double decel) {}
    private Reading reading = new Reading(null, null, null, "WHEEL SPEED", null, null, null, null, null);

    StreetDash(Context context) {
        super(context);
        setContentDescription("Street cockpit. No vehicle telemetry.");
    }

    void show(Telemetry.Position position, Telemetry.Engine engine, Telemetry.Vehicle vehicle, Double decel) {
        boolean front = vehicle != null && vehicle.has(9);
        boolean rear = vehicle != null && vehicle.has(5);
        boolean gps = position != null && position.valid();
        Double speed = front ? Double.valueOf(vehicle.frontKmh())
                : rear ? Double.valueOf(vehicle.rearKmh()) : gps ? Double.valueOf(position.speed() * .036) : null;
        String source = front ? "FRONT WHEEL" : rear ? "REAR WHEEL" : gps ? "GPS SPEED" : "WHEEL SPEED";
        boolean engineValid = engine != null && engine.valid();
        boolean temperature = vehicle != null && vehicle.has(3);
        Integer power = vehicle != null && vehicle.has(10) ? Integer.valueOf(vehicle.pwrDash())
                : vehicle != null && vehicle.has(0) ? Integer.valueOf(vehicle.pwr()) : null;
        Reading next = new Reading(engineValid ? engine.rpm() : null, engineValid ? engine.gear() : null,
                speed, source, temperature ? vehicle.water() : null, temperature ? vehicle.air() : null,
                power, vehicle != null && vehicle.has(0) ? vehicle.tcs() : null, decel);
        if (Objects.equals(reading, next)) return;
        reading = next;
        setContentDescription("Street cockpit. " + number(next.rpm) + " RPM, gear " + gear(next.gear)
                + ", " + number(next.speed) + " km/h, deceleration " + decimal(next.decel) + " metres per second squared.");
        invalidate();
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        setMeasuredDimension(width, resolveSize(Math.round(width * HEIGHT / WIDTH), heightSpec));
    }

    private static String number(Number value) {
        return value == null ? "—" : String.format(Locale.ROOT, "%.0f", value.doubleValue());
    }
    private static String decimal(Double value) {
        return value == null ? "—" : String.format(Locale.ROOT, "%.1f", value);
    }
    private static String gear(Integer value) {
        return value == null ? "—" : value == 0 ? "N" : value >= 1 && value <= 6 ? value.toString() : "—";
    }

    private void text(Canvas canvas, String value, float x, float y, float size, int color, Paint.Align align) {
        paint.setColor(color);
        paint.setTypeface(medium);
        paint.setTextSize(size);
        paint.setTextAlign(align);
        canvas.drawText(value, x, y, paint);
    }

    private void rect(Canvas canvas, float left, float top, float right, float bottom, float radius, int color) {
        paint.setColor(color);
        canvas.drawRoundRect(left, top, right, bottom, radius, radius, paint);
    }

    private void tile(Canvas canvas, String label, String value, float x, float width, int color) {
        rect(canvas, x, 153, x + width, 180, 3, TILE);
        text(canvas, label, x + 5, 163, 8, MUTED, Paint.Align.LEFT);
        text(canvas, value, x + 5, 176, 12, color, Paint.Align.LEFT);
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float scale = Math.min(getWidth() / WIDTH, getHeight() / HEIGHT);
        canvas.save();
        canvas.translate((getWidth() - WIDTH * scale) / 2, (getHeight() - HEIGHT * scale) / 2);
        canvas.scale(scale, scale);
        rect(canvas, 0, 0, WIDTH, HEIGHT, 8, PANEL);
        text(canvas, "ENGINE SPEED  /  ×1000 r/min", 10, 15, 9, MUTED, Paint.Align.LEFT);
        text(canvas, number(reading.rpm) + " RPM", 350, 16, 13,
                reading.rpm != null && reading.rpm >= 10500 ? RED : CYAN, Paint.Align.RIGHT);

        float step = 338f / 48;
        for (int i = 0; i < 48; i++) {
            float x = 10 + i * step;
            float top = 60 - 18 - Math.min(i / 12f, 1) * 8;
            boolean red = i >= 42;
            segment.rewind();
            segment.moveTo(x + 2, top);
            segment.lineTo(x + step + 1, top);
            segment.lineTo(x + step - 1, 60);
            segment.lineTo(x, 60);
            segment.close();
            paint.setColor(red ? RED_TRACK : TRACK);
            canvas.drawPath(segment, paint);
            if (reading.rpm != null && reading.rpm > i * 250) {
                canvas.save();
                float fraction = Math.min(1, (reading.rpm - i * 250) / 250f);
                canvas.clipRect(x, top, x + (step + 1) * fraction, 60);
                paint.setColor(red ? RED : CYAN);
                canvas.drawPath(segment, paint);
                canvas.restore();
            }
        }
        for (int i = 0; i <= 12; i++)
            text(canvas, Integer.toString(i), 11 + i * 338f / 12,
                    37 - Math.min(i / 3f, 1) * 8, 8, i >= 11 ? RED : MUTED, Paint.Align.CENTER);

        boolean neutral = Integer.valueOf(0).equals(reading.gear);
        rect(canvas, 10, 68, 34, 91, 11, neutral ? 0xff164b38 : TILE);
        text(canvas, "N", 22, 85, 15, neutral ? GREEN : TRACK, Paint.Align.CENTER);
        text(canvas, "DECEL", 10, 102, 9, CYAN, Paint.Align.LEFT);
        for (int i = 0; i < 12; i++)
            rect(canvas, 10, 142 - i * 3, 26, 144 - i * 3, 0.6f,
                    reading.decel != null && reading.decel >= i + .5 ? CYAN : TRACK);
        text(canvas, "12", 29, 111, 7, MUTED, Paint.Align.LEFT);
        text(canvas, "0", 29, 145, 7, MUTED, Paint.Align.LEFT);
        text(canvas, decimal(reading.decel), 44, 128, 12, WHITE, Paint.Align.LEFT);
        text(canvas, "m/s²", 44, 139, 8, MUTED, Paint.Align.LEFT);

        text(canvas, number(reading.speed), 178, 126, 53, WHITE, Paint.Align.CENTER);
        text(canvas, "km/h  ·  " + reading.speedSource, 178, 142, 9, MUTED, Paint.Align.CENTER);
        rect(canvas, 275, 68, 350, 146, 6, TILE);
        text(canvas, "GEAR", 312, 81, 9, MUTED, Paint.Align.CENTER);
        text(canvas, gear(reading.gear), 312, 125, 42, neutral ? GREEN : WHITE, Paint.Align.CENTER);
        String gearState = neutral ? "NEUTRAL" : Integer.valueOf(7).equals(reading.gear) ? "SHIFTING"
                : reading.gear != null && reading.gear >= 1 && reading.gear <= 6 ? "ENGAGED" : "UNAVAILABLE";
        text(canvas, gearState, 312, 140, 8, MUTED, Paint.Align.CENTER);
        tile(canvas, "COOLANT", number(reading.coolant) + " °C", 10, 83, WHITE);
        tile(canvas, "AIR", number(reading.air) + " °C", 97, 83, WHITE);
        tile(canvas, "ODO", "— km", 184, 67, MUTED);
        tile(canvas, "FUEL", "—", 255, 95, MUTED);

        rect(canvas, 10, 185, 157, 212, 4, 0xff123d40);
        rect(canvas, 14, 190, 17, 207, 1, CYAN);
        text(canvas, "STREET", 24, 203, 15, CYAN, Paint.Align.LEFT);
        rect(canvas, 161, 185, 253, 212, 4, TILE);
        text(canvas, "PWR", 168, 202, 10, MUTED, Paint.Align.LEFT);
        text(canvas, number(reading.power), 244, 205, 18, WHITE, Paint.Align.RIGHT);
        rect(canvas, 257, 185, 350, 212, 4, TILE);
        text(canvas, "TCS", 264, 202, 10, MUTED, Paint.Align.LEFT);
        text(canvas, number(reading.tcs), 341, 205, 18, WHITE, Paint.Align.RIGHT);
        canvas.restore();
    }
}
