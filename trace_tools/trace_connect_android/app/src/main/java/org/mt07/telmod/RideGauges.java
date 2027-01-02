package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.view.View;

import java.util.Locale;
import java.util.Objects;

/** Ground speed and filter attitude, with engine telemetry on the live dashboard. */
final class RideGauges extends View {
    static final int HEIGHT_DP = 296;
    private static final int TEXT = 0xffeff8ff;
    private static final int MUTED = 0xffa4bccf;
    private static final int TRACK = 0xff3c5262;
    private static final int LEAN = 0xff67e2be;
    private static final int SKY = 0xff294665;
    private static final int GROUND = 0xff784e36;
    private static final int HORIZON = 0xffe4ecea;
    private static final int PITCH_LADDER = 0x9cecf4eb;
    private static final int REDLINE = 0xffff716e;
    private static final int REDLINE_TRACK = 0xff743743;
    private static final int REDLINE_RPM = 10_500;
    private static final int MAX_RPM = 12_000;
    private static final int SEGMENT_RPM = 250;
    private static final String[] RPM_LABELS = {"0", "1", "2", "3", "4", "5", "6",
            "7", "8", "9", "10", "11", "12"};
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path horizonClip = new Path();
    private final float density;
    private Telemetry.Lean attitude;
    private Telemetry.Position position;
    private Telemetry.Vehicle vehicle;
    private Telemetry.Engine engine;
    private boolean initializing;
    private boolean leanAvailable = true;
    private RideMetrics.Speed speed = RideMetrics.speed(null, null);

    RideGauges(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
    }

    void setLeanAvailable(boolean available) { leanAvailable = available; invalidate(); }

    void show(Telemetry.Position p, Telemetry.Lean l, Telemetry.Engine e, Telemetry.Vehicle v) {
        boolean init = l != null && l.aiding() == 0;
        if (l != null && (l.aiding() < 1 || l.aiding() > 3)) l = null;
        if (e != null && !e.valid()) e = null;
        if (initializing == init && Objects.equals(attitude, l) && Objects.equals(engine, e)
                && Objects.equals(vehicle, v) && Objects.equals(position, p)) return;
        initializing = init;
        attitude = l;
        position = p;
        vehicle = v;
        engine = e;
        speed = RideMetrics.speed(v, p);
        setContentDescription("Lean " + leanText() + leanSide() + ", " + pitchText() + ", "
                + speed.source() + " " + speedText() + " km/h, " + rpm() + " RPM, gear " + gear()
                + ", throttle grip " + throttle() + ", inferred braking " + brake());
        invalidate();
    }

    private String rpm() { return engine == null ? "—" : Integer.toString(engine.rpm()); }
    private String gear() {
        if (engine == null) return "—";
        return switch (engine.gear()) {
            case 0 -> "N"; case 7 -> "↔"; case 1,2,3,4,5,6 -> Integer.toString(engine.gear());
            default -> "—";
        };
    }

    private String throttle() {
        return vehicle != null && vehicle.has(6) ? Math.round(vehicle.aps()) + "%" : "—";
    }

    private String brake() {
        return vehicle == null || vehicle.virtualBrake() == null ? "—" : vehicle.virtualBrake() ? "Active" : "Off";
    }

    @Override protected void onDraw(Canvas c) {
        super.onDraw(c);
        c.save();
        c.scale(density, density);
        float w = getWidth() / density;
        float side = w * .74f;
        drawHorizon(c, w * .24f, 68, Math.min(64, w * .22f));
        text(c, "LEAN ANGLE", side, 16, 11, MUTED, true);
        text(c, leanText() + leanSide(), side, 61, Math.min(w * .11f, 38), TEXT, true);
        text(c, pitchText(), side, 88, 16, TEXT, true);
        text(c, aidingText(), side, 112, Math.min(13, w / 23), LEAN, false);
        text(c, speedText(), .17f*w, 167, 26, TEXT, true);
        text(c, speed.source(), .17f*w, 185, 11, MUTED, true);
        text(c, "km/h", .17f*w, 199, 10, MUTED, false);
        text(c, rpm(), .53f*w, 167, 26, engine != null && engine.rpm() >= REDLINE_RPM ? REDLINE : TEXT, true);
        text(c, "RPM", .53f*w, 185, 11, MUTED, true);
        text(c, gear(), .87f*w, 167, 26, TEXT, true);
        text(c, "Gear", .87f*w, 185, 11, MUTED, true);
        drawTachometer(c, w);
        text(c, "Throttle grip", w*.24f, 258, 12, MUTED, false);
        text(c, throttle(), w*.24f, 282, 18, TEXT, true);
        text(c, "Inferred braking", side, 258, 12, MUTED, false);
        text(c, brake(), side, 282, 18, "Active".equals(brake()) ? LEAN : TEXT, true);
        c.restore();
    }

    private void drawTachometer(Canvas canvas, float width) {
        int current = engine == null ? 0 : engine.rpm();
        // Keep the end labels centered inside the view on narrow phones.
        float size = Math.min(10, width / 26);
        float span = width - 2 * size;
        float step = span * SEGMENT_RPM / MAX_RPM;
        float inset = Math.min(1, step * .12f);
        paint.setStyle(Paint.Style.FILL);
        for (int rpm = 0; rpm < MAX_RPM; rpm += SEGMENT_RPM) {
            float x = size + span * rpm / MAX_RPM;
            boolean red = rpm >= REDLINE_RPM;
            boolean active = current > rpm || (rpm == REDLINE_RPM && current == rpm);
            paint.setColor(active ? (red ? REDLINE : LEAN) : (red ? REDLINE_TRACK : TRACK));
            canvas.drawRoundRect(x + inset, 207, x + step - inset, 225, 1.5f, 1.5f, paint);
        }
        for (int i = 0; i < RPM_LABELS.length; i++) {
            int rpm = i * 1000;
            float x = size + span * rpm / MAX_RPM;
            int color = rpm >= REDLINE_RPM ? REDLINE : MUTED;
            text(canvas, RPM_LABELS[i], x, 240, size, color, true);
        }
    }

    private void drawHorizon(Canvas canvas, float x, float y, float radius) {
        final boolean valid = attitude != null;
        final int accent = valid ? LEAN : MUTED;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(valid ? SKY : TRACK);
        canvas.drawCircle(x, y, radius, paint);

        if (valid) {
            horizonClip.rewind();
            horizonClip.addCircle(x, y, radius, Path.Direction.CW);
            canvas.save();
            canvas.clipPath(horizonClip);
            canvas.translate(x, y);

            // Move the scene opposite the bike's roll. Positive pitch lowers the ground.
            canvas.rotate(-attitude.roll() / 100f);
            float pitch = Math.max(-35f, Math.min(35f, attitude.pitch() / 100f));
            float offset = pitch * radius / 40f;
            float span = radius * 2f;
            paint.setColor(GROUND);
            canvas.drawRect(-span, offset, span, span, paint);
            line(canvas, -span, offset, span, offset, HORIZON, 1.5f);
            for (int step = -2; step <= 2; step++) {
                if (step == 0) {
                    continue;
                }
                float halfWidth = radius * (Math.abs(step) == 1 ? 0.2f : 0.12f);
                float tickY = offset + step * radius / 4f;
                line(canvas, -halfWidth, tickY, halfWidth, tickY, PITCH_LADDER, 1f);
            }
            canvas.restore();
        }

        stroke(accent, 1f);
        canvas.drawCircle(x, y, radius, paint);
        for (int bank = -60; bank <= 60; bank += 15) {
            double angle = Math.toRadians(bank);
            float dx = (float) Math.sin(angle);
            float dy = -(float) Math.cos(angle);
            float inner = radius * (bank % 30 == 0 ? 0.87f : 0.93f);
            line(canvas, x + radius * dx, y + radius * dy,
                    x + inner * dx, y + inner * dy, MUTED, 1f);
        }
        line(canvas, x - radius * 0.4f, y, x - 6, y, accent, 2f);
        line(canvas, x + 6, y, x + radius * 0.4f, y, accent, 2f);
        stroke(accent, 1.5f);
        canvas.drawCircle(x, y, 2.5f, paint);
    }

    private String speedText() {
        return speed.kmh() == null ? "—" : Long.toString(Math.round(speed.kmh()));
    }

    private String leanText() {
        return attitude == null ? "—" : String.format(Locale.ROOT, "%.1f°",
                Math.abs(attitude.roll() / 100.0));
    }

    private String leanSide() {
        return attitude == null || attitude.roll() == 0 ? ""
                : attitude.roll() > 0 ? " R" : " L";
    }

    private String pitchText() {
        return attitude == null ? "Pitch —"
                : String.format(Locale.ROOT, "Pitch %+.1f°", attitude.pitch() / 100.0);
    }

    private String aidingText() {
        if (attitude == null) {
            return initializing ? "Initializing" : leanAvailable ? "Waiting for lean" : "No recorded lean";
        }
        return switch (attitude.aiding()) {
            case 1 -> "Gyro only";
            case 2 -> "Gravity aided";
            case 3 -> "GNSS aided";
            default -> "Lean";
        };
    }

    private void line(Canvas canvas, float x1, float y1, float x2, float y2, int color, float width) {
        stroke(color, width);
        canvas.drawLine(x1, y1, x2, y2, paint);
    }

    private void stroke(int color, float width) {
        paint.setColor(color);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(width);
        paint.setStrokeCap(Paint.Cap.ROUND);
    }

    private void text(Canvas canvas, String label, float x, float y, float size,
                      int color, boolean bold) {
        text(canvas, label, x, y, size, color, bold, Paint.Align.CENTER);
    }

    private void text(Canvas canvas, String label, float x, float y, float size,
                      int color, boolean bold, Paint.Align align) {
        paint.setColor(color);
        paint.setStyle(Paint.Style.FILL);
        paint.setTypeface(bold ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        paint.setTextSize(size);
        paint.setTextAlign(align);
        canvas.drawText(label, x, y, paint);
    }
}
