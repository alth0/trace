package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.view.View;

/** Live engine speed and gear from the vehicle CAN bus. */
final class TachometerView extends View {
    private static final int MAX_RPM = 12_000;
    private static final int REDLINE_RPM = 10_500;
    private static final int TEXT = 0xffeff8ff;
    private static final int MUTED = 0xffa4bccf;
    private static final int TRACK = 0xff3c5262;
    private static final int NEUTRAL = 0xff67e2be;
    private static final int RPM = 0xff79d8f6;
    private static final int REDLINE = 0xffff716e;
    private static final int REDLINE_TRACK = 0xff78363e;
    private static final String[] SCALE = {"0", "3k", "6k", "9k", "12k"};

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path trackClip = new Path();
    private final float density;
    private int rpm;
    private int gear = -1;

    TachometerView(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
        setContentDescription("Engine speed 0 RPM. Gear unavailable.");
    }

    void show(Telemetry.Engine sample) {
        int nextRpm = sample == null ? 0 : sample.rpm();
        int nextGear = sample == null || sample.gear() > 6 ? -1 : sample.gear();
        if (rpm == nextRpm && gear == nextGear) {
            return;
        }
        rpm = nextRpm;
        gear = nextGear;
        String gearDescription = gear == 0 ? "neutral" : gear < 0 ? "unavailable" : Integer.toString(gear);
        setContentDescription("Engine speed " + rpm + " RPM. Gear " + gearDescription + ".");
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float width = getWidth() / density;
        float left = 5;
        float right = width - 5;
        float barWidth = right - left;
        if (barWidth <= 0) {
            return;
        }

        canvas.save();
        canvas.scale(density, density);
        label(canvas, Integer.toString(rpm), left, 42, 34, TEXT, Paint.Align.LEFT, true);
        label(canvas, "RPM", left + 116, 41, 12, MUTED, Paint.Align.LEFT, false);
        float gearX = right - 21;
        label(canvas, "GEAR", gearX, 15, 10, MUTED, Paint.Align.CENTER, false);
        String gearText = gear == 0 ? "N" : gear < 0 ? "-" : Integer.toString(gear);
        label(canvas, gearText, gearX, 49, 30, gear == 0 ? NEUTRAL : gear < 0 ? MUTED : TEXT,
                Paint.Align.CENTER, true);

        float redline = left + barWidth * REDLINE_RPM / MAX_RPM;
        float fill = left + barWidth * Math.min(rpm, MAX_RPM) / MAX_RPM;
        trackClip.rewind();
        trackClip.addRoundRect(left, 59, right, 69, 5, 5, Path.Direction.CW);
        canvas.save();
        canvas.clipPath(trackClip);
        paint.setColor(TRACK);
        canvas.drawRect(left, 59, redline, 69, paint);
        paint.setColor(REDLINE_TRACK);
        canvas.drawRect(redline, 59, right, 69, paint);
        paint.setColor(RPM);
        canvas.drawRect(left, 59, Math.min(fill, redline), 69, paint);
        if (fill > redline) {
            paint.setColor(REDLINE);
            canvas.drawRect(redline, 59, fill, 69, paint);
        }
        canvas.restore();

        for (int i = 0; i < SCALE.length; i++) {
            float x = left + barWidth * i / (SCALE.length - 1);
            Paint.Align align = i == 0 ? Paint.Align.LEFT
                    : i == SCALE.length - 1 ? Paint.Align.RIGHT : Paint.Align.CENTER;
            label(canvas, SCALE[i], x, 88, 11, MUTED, align, false);
        }
        canvas.restore();
    }

    private void label(Canvas canvas, String text, float x, float y, float size,
                       int color, Paint.Align align, boolean bold) {
        paint.setColor(color);
        paint.setTextSize(size);
        paint.setTextAlign(align);
        paint.setTypeface(bold ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        canvas.drawText(text, x, y, paint);
    }
}
