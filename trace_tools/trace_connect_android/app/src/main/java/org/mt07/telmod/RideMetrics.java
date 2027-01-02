package org.mt07.telmod;

import java.util.Locale;

/** Shared by the packet consumer and MotoLog reader. Never driven by redraws. */
final class RideMetrics {
    record Speed(Double kmh, String source) {}

    static Speed speed(Telemetry.Vehicle v, Telemetry.Position p) {
        if (v != null && v.has(9)) return new Speed(v.frontKmh(), "Front wheel");
        if (v != null && v.has(5)) return new Speed(v.rearKmh(), "Rear wheel");
        if (p != null && p.valid()) return new Speed(p.speed() * .036, "GNSS");
        return new Speed(null, "Speed");
    }

    private double left = -1, right = -1, pitch = -1, peak = -1, distance = -1;
    private long wheelTime = -1;
    private Telemetry.Position previous;

    void observe(Telemetry.Sample sample) {
        if (sample instanceof Telemetry.Lean l && l.aiding() >= 1 && l.aiding() <= 3) {
            left = Math.max(Math.max(left, 0), -l.roll() / 100.);
            right = Math.max(Math.max(right, 0), l.roll() / 100.);
            pitch = Math.max(pitch, Math.abs(l.pitch() / 100.));
        } else if (sample instanceof Telemetry.Vehicle v) {
            Double speed = speed(v, null).kmh();
            wheelTime = speed == null ? -1 : v.timestamp();
            if (speed != null) peak = Math.max(peak, speed);
        } else if (sample instanceof Telemetry.Position p) {
            if (!p.valid()) { previous = null; return; }
            if (wheelTime < 0 || (int)(p.timestamp() - wheelTime) > 1000)
                peak = Math.max(peak, p.speed() * .036);
            if (previous != null) {
                int dt = (int)(p.timestamp() - previous.timestamp());
                if (dt <= 0) return;
                if (dt <= 2000)
                    distance = Math.max(0, distance) + (p.speed() + (double) previous.speed()) * dt / 200000000.;
            }
            previous = p;
        }
    }

    private static String value(double v, String unit) {
        return v < 0 ? "—" : String.format(Locale.ROOT, "%.1f%s", v, unit);
    }

    String summary() {
        return "Lean  " + value(left, "°") + " L / " + value(right, "°") + " R   ·   Peak |pitch|  " + value(pitch, "°")
            + "\nMax speed  " + value(peak, " km/h") + "   ·   GNSS distance  " + value(distance, " km");
    }
}
