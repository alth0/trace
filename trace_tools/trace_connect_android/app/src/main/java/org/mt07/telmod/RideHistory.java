package org.mt07.telmod;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;

final class RideHistory extends View {
    private static final int COUNT = 480;
    private static final int SPEED = 0xff77e9d1, LEAN = 0xff82acff;
    private final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float[] speed = new float[COUNT], lean = new float[COUNT];
    private float peak = 1, duration = 1, cursor;
    private boolean loaded;

    RideHistory(Context context) { super(context); }

    void load(ReplayLog log) {
        duration = Math.max(1, log.durationMs);
        for (int i = 0; i < COUNT; i++) {
            var f = log.at((int)(i * duration / (COUNT - 1)));
            Double kmh = RideMetrics.speed(f.vehicle(), f.position()).kmh();
            speed[i] = kmh == null ? Float.NaN : kmh.floatValue();
            if (kmh != null) peak = Math.max(peak, speed[i]);
            lean[i] = f.lean() == null || f.lean().aiding() < 1 || f.lean().aiding() > 3
                    ? Float.NaN : f.lean().roll() / 100f;
        }
        loaded = true;
        invalidate();
    }

    void seek(int time) {
        cursor = time / duration;
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        if (!loaded) return;
        float density = getResources().getDisplayMetrics().density;
        float step = getWidth() / (float)(COUNT - 1);
        pen.setTextSize(11 * density);
        pen.setStrokeWidth(1.3f * density);
        pen.setColor(SPEED);
        canvas.drawText("Speed", 0, 12 * density, pen);
        pen.setColor(LEAN);
        canvas.drawText("Lean", 45 * density, 12 * density, pen);
        for (int i = 1; i < COUNT; i++) {
            float x = i * step;
            if (Float.isFinite(speed[i-1]) && Float.isFinite(speed[i])) {
                pen.setColor(SPEED);
                canvas.drawLine(x-step, (65-46*speed[i-1]/peak)*density, x, (65-46*speed[i]/peak)*density, pen);
            }
            if (Float.isFinite(lean[i-1]) && Float.isFinite(lean[i])) {
                pen.setColor(LEAN);
                canvas.drawLine(x-step, y(lean[i-1])*density, x, y(lean[i])*density, pen);
            }
        }
        pen.setColor(0xffeff8ff);
        canvas.drawLine(cursor*getWidth(), 16*density, cursor*getWidth(), 67*density, pen);
    }

    private float y(float roll) { return 42 - 23*Math.min(1, Math.max(-1, roll / 60)); }
}
