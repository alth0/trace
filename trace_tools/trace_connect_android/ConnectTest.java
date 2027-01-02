package org.mt07.telmod;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.UUID;

/** Host-JVM tests. No Android framework, emulator or BLE hardware required. */
public final class ConnectTest {
    private static void check(boolean value, String test) {
        if (!value) throw new AssertionError(test);
    }

    private static ByteBuffer packet(int ms, int size) {
        return ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN).putInt(ms - 100);
    }

    private static void put(CaptureFile out, UUID type, ByteBuffer bytes, boolean marked) throws Exception {
        out.append(new Telemetry.Packet(type, bytes.array()), marked);
    }

    public static void main(String[] args) throws Exception {
        var root = Files.createDirectories(Path.of(args[0]));
        if (args.length > 1) {
            try (var input = Files.newInputStream(root.resolve("windows.mlog"))) {
                ReplayLog win = ReplayLog.read(input);
                check(win.durationMs == 201 && win.markerTimes.equals(List.of(40)), "Windows wrap");
                check(win.at(82).engine().gear() == 2 && win.at(82).lean().roll() == 3200, "Windows frame");
                check(win.at(82).vehicle().frontKmh() == 87, "Windows wheel speed");
            }
            System.out.println("Windows to Android MotoLog passed");
            return;
        }
        File file;
        try (CaptureFile out = new CaptureFile(root.toFile(), true)) {
            file = out.file;
            put(out, Telemetry.POSITION, packet(0, 20).putShort(16, (short) 10000).put(18, (byte) 131), false);
            put(out, Telemetry.LEAN, packet(250, 9).putShort((short) -4200).putShort((short) 335).put((byte) 3), true);
            put(out, Telemetry.VEHICLE, packet(250, 20).putShort((short) 0xa20).put(7, (byte) 64)
                    .putShort(11, (short) 8750).putShort(13, (short) 8700), true);
            put(out, Telemetry.POSITION, packet(1000, 20).putShort(16, (short) 10000).put(18, (byte) 131), false);
            put(out, Telemetry.LEAN, packet(5000, 9).putShort((short) 9000), false);
        }
        byte[] raw = Files.readAllBytes(file.toPath());
        Files.delete(file.toPath());
        byte[] partial = java.util.Arrays.copyOf(raw, raw.length + 2);
        partial[raw.length] = 4;
        Files.write(root.resolve("android.mlog"), partial);
        ReplayLog ride = ReplayLog.read(new ByteArrayInputStream(partial));
        check(ride.partial && ride.durationMs == 5000 && ride.markerTimes.equals(List.of(250)), "Partial log and wrap");
        String summary = ride.summary();
        check(summary.contains("42.0° L") && summary.contains("0.1 km") && !summary.contains("90.0°"), "Summary");
        check(ride.at(4000).vehicle() == null && ride.at(4000).lean() == null, "Stale tracks");
        var first = ride.at(250);
        check(first.vehicle().virtualBrake() && ride.summary().equals(summary), "Stable stats on seek");
        check(RideMetrics.speed(first.vehicle(), first.position()).kmh() == 87, "Front wheel");
        var rear = new Telemetry.Vehicle(0, 32, 0, 64, 0, 0, 0, 8750, 0, 0, 0, 0);
        check(rear.virtualBrake() == null && RideMetrics.speed(rear, null).kmh() == 87.5, "Rear and invalid brake");
        check(RideMetrics.speed(null, first.position()).kmh() == 360, "GNSS fallback");
        check(RideMetrics.speed(null, null).kmh() == null, "No speed");
        var session = new TelemetrySession();
        session.accept(first.vehicle(), 0);
        check(session.report(10, true, true, true, true, true).health().contains("CAN OK"), "CAN health");
        check(session.report(1200, true, true, true, true, true).health().contains("CAN stale"), "CAN timeout");
        System.out.println("Android telemetry and MotoLog tests passed");
    }
}
