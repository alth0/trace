package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.View;

import java.util.Locale;
import java.util.Objects;

/** Ground speed and filter attitude from the board's live telemetry. */
final class RideGauges extends View {
    private static final int TEXT = 0xffeff8ff;
    private static final int MUTED = 0xffa4bccf;
    private static final int TRACK = 0xff3c5262;
    private static final int SPEED = 0xff79d8f6;
    private static final int LEAN = 0xff67e2be;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF arc = new RectF();
    private final float density;
    private Telemetry.Position position;
    private Telemetry.Lean attitude;
    private boolean leanAvailable = true;

    RideGauges(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
    }

    void setLeanAvailable(boolean available) {
        leanAvailable = available;
        if (!available) {
            setContentDescription("Recorded GPS speed. This recording has no onboard lean estimate.");
        }
        invalidate();
    }

    void show(Telemetry.Position fix, Telemetry.Lean estimate) {
        if (fix != null && !fix.valid()) {
            fix = null;
        }
        if (estimate != null && estimate.aiding() == 0) {
            estimate = null;
        }
        if (Objects.equals(position, fix) && Objects.equals(attitude, estimate)) {
            return;
        }
        position = fix;
        attitude = estimate;
        setContentDescription("GPS speed " + speedText() + " kilometers per hour. "
                + (attitude == null ? (leanAvailable ? "Waiting for lean estimate." : "No recorded lean.")
                : "Lean " + leanText() + " " + leanSide() + ". " + pitchText() + "."));
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float width = getWidth() / density;
        float height = getHeight() / density;
        canvas.save();
        canvas.scale(density, density);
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

        drawArc(canvas, leanX, centerY, radius, 210, 120, TRACK, 7);
        line(canvas, leanX, centerY - radius - 4, leanX, centerY - radius + 3, MUTED, 1);
        if (attitude != null) {
            float roll = attitude.roll() / 100f;
            float sweep = Math.max(-60, Math.min(60, roll));
            drawArc(canvas, leanX, centerY, radius, 270 + Math.min(0, sweep),
                    Math.abs(sweep), LEAN, 7);
            canvas.save();
            canvas.rotate(roll, leanX, centerY - 15);
            line(canvas, leanX - 18, centerY - 15, leanX + 18, centerY - 15, LEAN, 3);
            line(canvas, leanX, centerY - 20, leanX, centerY - 10, LEAN, 3);
            canvas.restore();
        } else {
            line(canvas, leanX - 18, centerY - 15, leanX + 18, centerY - 15, TRACK, 3);
        }
        text(canvas, leanText() + leanSide(), leanX, centerY + 25, 26, TEXT, true);
        text(canvas, pitchText(), leanX, centerY + 47, 12, MUTED, false);
        text(canvas, aidingText(), leanX, centerY + 64, 11, MUTED, false);
        canvas.restore();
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
        paint.setColor(color);
        paint.setStyle(Paint.Style.FILL);
        paint.setTypeface(bold ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        paint.setTextSize(size);
        paint.setTextAlign(Paint.Align.CENTER);
        canvas.drawText(label, x, y, paint);
    }
}
