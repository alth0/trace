package org.mt07.telmod;

import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.Map;
import java.util.Locale;

/** Serialized by CaptureService with recording boundaries and event markers. */
final class TelemetrySession {
    private static final class Stream {
        Telemetry.Sample value;
        long received;
        final ArrayDeque<Long> times = new ArrayDeque<>();
        void trim(long now) {
            while (!times.isEmpty() && now - times.peek() >= 1000) times.remove();
        }
    }

    private final Map<Class<?>, Stream> streams = new HashMap<>();
    private RideMetrics metrics = new RideMetrics();
    private long started, nextReport;
    private int imuInterval;
    private String summary = "", health = "", rates = "";

    void start(long now) {
        metrics = new RideMetrics();
        started = now;
        nextReport = 0;
    }

    void accept(Telemetry.Sample value, long now) {
        Stream s = streams.computeIfAbsent(value.getClass(), key -> new Stream());
        if (value instanceof Telemetry.Imu && s.value != null)
            imuInterval = (int)(value.timestamp() - s.value.timestamp());
        s.value = value;
        s.received = now;
        s.times.add(now);
        s.trim(now);
        metrics.observe(value);
    }

    <T extends Telemetry.Sample> T get(Class<T> type) {
        Stream s = streams.get(type);
        return s == null ? null : type.cast(s.value);
    }

    long received(Class<?> type) {
        Stream s = streams.get(type);
        return s == null ? 0 : s.received;
    }

    private String status(Class<?> type, long now, boolean available) {
        if (!available) return "unavailable";
        Stream stream = streams.get(type);
        if (stream == null) return "waiting";
        if (now - stream.received > (type == Telemetry.Vehicle.class || type == Telemetry.Engine.class ? 1000 : 2000))
            return "stale";
        Telemetry.Sample v = stream.value;
        if ((v instanceof Telemetry.Vehicle can && can.mask() == 0)
                || (v instanceof Telemetry.Position p && !p.valid())
                || (v instanceof Telemetry.Lean l && (l.aiding() < 1 || l.aiding() > 3))
                || (v instanceof Telemetry.Engine e && !e.valid())
                || (v instanceof Telemetry.Gps gps && !gps.valid())) return "invalid";
        return "OK";
    }

    record Report(String health, String rates, String summary) {}

    Report report(long now, boolean ready, boolean core, boolean hasVehicle, boolean hasEngine, boolean hasGps) {
        if (now >= nextReport) {
            nextReport = now + 250;
            summary = metrics.summary();
            health = "CAN " + status(Telemetry.Vehicle.class, now, ready && hasVehicle)
                    + "   ·   IMU " + status(Telemetry.Imu.class, now, ready)
                    + "   ·   GNSS " + status(Telemetry.Position.class, now, ready);
            StringBuilder details = new StringBuilder();
            for (Class<?> type : new Class<?>[]{Telemetry.Imu.class, Telemetry.Position.class, Telemetry.Gps.class,
                    Telemetry.Lean.class, Telemetry.Engine.class, Telemetry.Vehicle.class}) {
                Stream stream = streams.get(type);
                boolean supported = type == Telemetry.Vehicle.class ? hasVehicle :
                        type == Telemetry.Engine.class ? hasEngine : type == Telemetry.Gps.class ? hasGps :
                        type != Telemetry.Lean.class || core;
                details.append(type.getSimpleName()).append("  ").append(status(type, now, ready && supported));
                if (stream != null) {
                    stream.trim(now);
                    details.append("  ·  ").append(stream.times.size()).append(" Hz  ·  ")
                            .append(now - stream.received).append(" ms ago");
                }
                details.append('\n');
            }
            Telemetry.Lean tilt = get(Telemetry.Lean.class);
            if (tilt != null && now - received(Telemetry.Lean.class) <= 2000) {
                String mode = switch (tilt.aiding()) {
                    case 1 -> "Gyro only"; case 2 -> "Gravity aided"; case 3 -> "GNSS aided"; default -> "Initializing";
                };
                if (tilt.aiding() >= 1 && tilt.aiding() <= 3)
                    details.append(String.format(Locale.ROOT, "Roll %+.1f°   Pitch %+.1f°   ·   ", tilt.roll()/100., tilt.pitch()/100.));
                details.append(mode).append('\n');
            }
            if (imuInterval > 0 && now - received(Telemetry.Imu.class) <= 2000)
                details.append("IMU packet interval  ").append(imuInterval).append(" ms");
            rates = details.toString().trim();
        }
        return new Report(health, rates, summary);
    }

    String clock(long now) {
        long seconds = (now - started) / 1000;
        return String.format(Locale.ROOT, "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    }
}
