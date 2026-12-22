package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.View;

import java.util.Locale;
import java.util.Objects;

/** Ground speed and filter attitude, with engine telemetry on the live dashboard. */
final class RideGauges extends View {
    static final int HEIGHT_DP = 166;
    static final int ENGINE_HEIGHT_DP = 96;
    private static final int MAX_RPM = 12_000;
    private static final int REDLINE_RPM = 10_500;
    private static final int TEXT = 0xffeff8ff;
    private static final int MUTED = 0xffa4bccf;
    private static final int TRACK = 0xff3c5262;
    private static final int SPEED = 0xff79d8f6;
    private static final int LEAN = 0xff67e2be;
    private static final int SKY = 0xff294665;
    private static final int GROUND = 0xff784e36;
    private static final int HORIZON = 0xffe4ecea;
    private static final int PITCH_LADDER = 0x9cecf4eb;
    private static final int REDLINE = 0xffff716e;
    private static final int REDLINE_TRACK = 0xff78363e;
    private static final String[] RPM_SCALE = {"0", "3k", "6k", "9k", "12k"};

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF arc = new RectF();
    private final Path horizonClip = new Path();
    private final Path rpmClip = new Path();
    private final float density;
    private boolean showEngine;
    private Telemetry.Position position;
    private Telemetry.Lean attitude;
    private boolean leanAvailable = true;
    private int rpm;
    private int gear = -1;

    RideGauges(Context context) {
        this(context, false);
    }

    RideGauges(Context context, boolean showEngine) {
        super(context);
        this.showEngine = showEngine;
        density = getResources().getDisplayMetrics().density;
        if (showEngine) {
            describeReadings();
        }
    }

    void setLeanAvailable(boolean available) {
        leanAvailable = available;
        if (!available) {
            setContentDescription("Recorded GPS speed. This recording has no onboard lean estimate.");
        }
        invalidate();
    }

    void setEngineAvailable(boolean available) {
        showEngine = available;
        invalidate();
    }

    void show(Telemetry.Position fix, Telemetry.Lean estimate) {
        show(fix, estimate, null);
    }

    void show(Telemetry.Position fix, Telemetry.Lean estimate, Telemetry.Engine engine) {
        if (fix != null && !fix.valid()) {
            fix = null;
        }
        if (estimate != null && estimate.aiding() == 0) {
            estimate = null;
        }
        boolean engineValid = showEngine && engine != null && engine.valid();
        int nextRpm = engineValid ? engine.rpm() : 0;
        int nextGear = engineValid && engine.gear() >= 0 && engine.gear() <= 7 ? engine.gear() : -1;
        if (Objects.equals(position, fix) && Objects.equals(attitude, estimate)
                && rpm == nextRpm && gear == nextGear) {
            return;
        }
        position = fix;
        attitude = estimate;
        rpm = nextRpm;
        gear = nextGear;
        describeReadings();
        invalidate();
    }

    private void describeReadings() {
        String engineDescription = showEngine
                ? "Engine speed " + rpm + " RPM. Gear "
                        + (gear == 0 ? "neutral" : gear == 7 ? "between gears" : gear < 0 ? "unavailable" : Integer.toString(gear)) + ". "
                : "";
        setContentDescription(engineDescription + "GPS speed " + speedText() + " kilometers per hour. "
                + (attitude == null ? (leanAvailable ? "Waiting for lean estimate." : "No recorded lean.")
                : "Lean " + leanText() + " " + leanSide() + ". " + pitchText() + "."));
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float width = getWidth() / density;
        float height = getHeight() / density;
        canvas.save();
        canvas.scale(density, density);
        if (showEngine) {
            drawEngine(canvas, width);
            canvas.translate(0, ENGINE_HEIGHT_DP);
            height -= ENGINE_HEIGHT_DP;
        }
        float radius = Math.min(width * 0.21f, (height - 28) * 0.48f);
        float centerY = height * 0.54f;
        float speedX = width * 0.25f;
        float leanX = width * 0.75f;

        drawArc(canvas, speedX, centerY, radius, 145, 250, TRACK, 7);
        if (position != null) {
            drawArc(canvas, speedX, centerY, radius, 145,
                    Math.min(1, position.speed() * 0.036f / 200) * 250, SPEED, 7);
        }
        text(canvas, "GPS SPEED", speedX, centerY - 19, 11, MUTED, false);
        text(canvas, speedText(), speedX, centerY + 13, 30, TEXT, true);
        text(canvas, "km/h", speedX, centerY + 33, 12, MUTED, false);

        drawHorizon(canvas, leanX, height * 0.34f, Math.min(width * 0.21f, height * 0.31f));
        text(canvas, leanText() + leanSide(), leanX, height - 36, 22, TEXT, true);
        text(canvas, pitchText(), leanX, height - 19, 12, MUTED, false);
        text(canvas, aidingText(), leanX, height - 4, 11, MUTED, false);
        canvas.restore();
    }

    private void drawEngine(Canvas canvas, float width) {
        float left = 5;
        float right = width - 5;
        float barWidth = right - left;
        if (barWidth <= 0) {
            return;
        }
        float gearX = right - 22;
        text(canvas, "RPM", left, 12, 11, MUTED, false, Paint.Align.LEFT);
        text(canvas, Integer.toString(rpm), left, 46, 34, rpm >= REDLINE_RPM ? REDLINE : TEXT,
                true, Paint.Align.LEFT);
        text(canvas, "GEAR", gearX, 12, 11, MUTED, false);
        String gearText = gear == 0 ? "N" : gear == 7 ? "↔" : gear < 0 ? "-" : Integer.toString(gear);
        text(canvas, gearText, gearX, 46, 34, gear == 0 ? LEAN : gear < 0 ? MUTED : TEXT, true);

        float redline = left + barWidth * REDLINE_RPM / MAX_RPM;
        float fill = left + barWidth * Math.min(rpm, MAX_RPM) / MAX_RPM;
        rpmClip.rewind();
        rpmClip.addRoundRect(left, 55, right, 65, 5, 5, Path.Direction.CW);
        canvas.save();
        canvas.clipPath(rpmClip);
        paint.setColor(TRACK);
        canvas.drawRect(left, 55, redline, 65, paint);
        paint.setColor(REDLINE_TRACK);
        canvas.drawRect(redline, 55, right, 65, paint);
        paint.setColor(SPEED);
        canvas.drawRect(left, 55, Math.min(fill, redline), 65, paint);
        if (fill > redline) {
            paint.setColor(REDLINE);
            canvas.drawRect(redline, 55, fill, 65, paint);
        }
        canvas.restore();

        for (int i = 0; i < RPM_SCALE.length; i++) {
            float x = left + barWidth * i / (RPM_SCALE.length - 1);
            Paint.Align align = i == 0 ? Paint.Align.LEFT
                    : i == RPM_SCALE.length - 1 ? Paint.Align.RIGHT : Paint.Align.CENTER;
            text(canvas, RPM_SCALE[i], x, 82, 11, MUTED, false, align);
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
        return position == null ? "—" : String.format(Locale.ROOT, "%.0f", position.speed() * 0.036);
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
            return leanAvailable ? "Waiting for lean" : "No recorded lean";
        }
        return switch (attitude.aiding()) {
            case 1 -> "Gyro only";
            case 2 -> "Accel aided";
            case 3 -> "GPS aided";
            default -> "Lean";
        };
    }

    private void drawArc(Canvas canvas, float x, float y, float radius, float start,
                         float sweep, int color, float thickness) {
        stroke(color, thickness);
        arc.set(x - radius, y - radius, x + radius, y + radius);
        canvas.drawArc(arc, start, sweep, false, paint);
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
