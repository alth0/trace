package org.mt07.telmod;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.UUID;

/** Wire values from TRACE-BLE, keeping the raw integer units in the capture. */
final class Telemetry {
    private static final String UUID_PREFIX = "4d740700-92b6-4ceb-91e2-9214783b";
    static final UUID SERVICE = UUID.fromString(UUID_PREFIX + "0001");
    static final UUID SIMULATOR_SERVICE = UUID.fromString(UUID_PREFIX + "0101");
    static final UUID IMU = UUID.fromString(UUID_PREFIX + "0002");
    static final UUID POSITION = UUID.fromString(UUID_PREFIX + "0003");
    static final UUID LEAN = UUID.fromString(UUID_PREFIX + "0004");
    static final UUID GPS = UUID.fromString(UUID_PREFIX + "0005");
    static final UUID CALIBRATION = UUID.fromString(UUID_PREFIX + "0006");
    static final UUID ENGINE = UUID.fromString(UUID_PREFIX + "0008");
    static final UUID GYRO_CALIBRATION = UUID.fromString(UUID_PREFIX + "0009");
    static final UUID BATTERY = UUID.fromString(UUID_PREFIX + "000a");
    static final UUID FOC = UUID.fromString(UUID_PREFIX + "000b");
    static final UUID VEHICLE = UUID.fromString(UUID_PREFIX + "000c");
    static final String CSV_HEADER = "kind,timestamp_ms,ax_raw,ay_raw,az_raw,gx_raw,gy_raw,gz_raw,"
            + "gps_epoch_ms,north_mm_s,east_mm_s,speed_accuracy_mm_s,position_valid,"
            + "latitude_e7,longitude_e7,altitude_mm,ground_speed_cm_s,fix_type,satellites";

    interface Sample {
        long timestamp();
    }

    interface ReplaySample extends Sample {
        String csvRow();
    }

    record Imu(long timestamp, int ax, int ay, int az, int gx, int gy, int gz)
            implements ReplaySample {
        @Override public String csvRow() {
            return row("imu", timestamp, 2, ax, ay, az, gx, gy, gz);
        }
    }

    record Position(long timestamp, int latitude, int longitude, int altitude, int speed,
                    int fix, int satellites, boolean valid) implements ReplaySample {
        @Override public String csvRow() {
            return row("position", timestamp, 12, valid ? 1 : 0,
                    latitude, longitude, altitude, speed, fix, satellites);
        }
    }

    record Gps(long timestamp, long epoch, int north, int east, long accuracy,
               boolean valid) implements ReplaySample {
        @Override public String csvRow() {
            return row("gps", timestamp, 8, epoch, north, east, accuracy, valid ? 1 : 0);
        }
    }

    record Lean(long timestamp, int roll, int pitch, int aiding) implements Sample {}

    record Engine(long timestamp, int rpm, int gear, boolean valid) implements Sample {}
    /** Extended CAN snapshot. Each validity bit represents an independently timed-out source. */
    record Vehicle(long timestamp, int mask, int gearTcs, int flags, int rearPulses,
                   int waterRaw, int airRaw, int rearRaw, int frontRaw,
                   int apsRaw, int tpsRaw, int commandRaw) implements Sample {
        boolean has(int signal) { return (mask & (1 << signal)) != 0; }
        int ecuGear() { return gearTcs & 7; }
        int tcs() { return (gearTcs >> 3) & 15; }
        int pwr() { return (flags & 3) + 1; }
        int pwrDash() { return ((flags >> 2) & 3) + 1; }
        boolean starter() { return (flags & 16) != 0; }
        boolean firstStart() { return (flags & 32) != 0; }
        Boolean virtualBrake() { return has(11) ? (flags & 64) != 0 : null; }
        boolean neutral() { return (flags & 128) != 0; }
        double water() { return waterRaw * .625 - 30; }
        double air() { return airRaw * .625 - 30; }
        double rearKmh() { return rearRaw / 100.0; }
        double frontKmh() { return frontRaw / 100.0; }
        double aps() { return apsRaw * 100.0 / 31672; }
        double tps() { return tpsRaw * 100.0 / 2310.4; }
        double commandedTps() { return commandRaw * 100.0 / 144.4; }
    }

    static final class DecelerationWindow {
        private record Speed(long time, double mps) {}
        private final java.util.ArrayList<Speed> samples = new java.util.ArrayList<>();
        private int source;
        private Double value;

        void reset() { samples.clear(); source = 0; value = null; }

        Double update(Vehicle sample) {
            if (sample == null || (!sample.has(5) && !sample.has(9))) { reset(); return null; }
            int nextSource = sample.has(5) ? 1 : 2;
            long time = sample.timestamp();
            int gap = samples.isEmpty() ? 0 : (int)(time - samples.get(samples.size() - 1).time());
            if (source != nextSource || gap < 0 || gap > 500) reset();
            source = nextSource;
            if (!samples.isEmpty() && samples.get(samples.size() - 1).time() == time) return value;
            double speed = (nextSource == 1 ? sample.rearKmh() : sample.frontKmh()) / 3.6;
            samples.add(new Speed(time, speed));
            while (samples.size() > 1 && (int)(time - samples.get(1).time()) >= 200) samples.remove(0);
            int dt = (int)(time - samples.get(0).time());
            value = dt >= 200 && dt <= 500 ? Math.max(0, (samples.get(0).mps() - speed) * 1000 / dt) : null;
            return value;
        }
    }

    record Battery(long timestamp, int millivolts, boolean valid) implements Sample {}
    record Foc(long timestamp, int ax, int ay, int az, int gx, int gy, int gz,
               int state, boolean applied) implements Sample {
        boolean inProgress() { return state == 1 || state == 2; }
    }

    record GyroCalibration(long timestamp, int x, int y, int z, int state,
                           boolean trimApplied) implements Sample {
        boolean inProgress() {
            return state == 1 || state == 2;
        }
    }

    record Calibration(long timestamp, int roll, int pitch, int yaw, int state) implements Sample {
        boolean inProgress() {
            return state == 1 || state == 2;
        }
    }

    record Packet(UUID characteristic, byte[] payload, Sample sample) {
        Packet(UUID characteristic, byte[] payload) {
            this(characteristic, payload, decode(characteristic, payload));
        }

        int tag() {
            return (int) (characteristic.getLeastSignificantBits() & 0x7f);
        }
    }

    static Sample decode(UUID characteristic, byte[] payload) {
        return decode(characteristic, payload, 0, payload.length);
    }

    static Sample decode(UUID characteristic, byte[] payload, int offset, int length) {
        var data = ByteBuffer.wrap(payload, offset, length).order(ByteOrder.LITTLE_ENDIAN);
        if (IMU.equals(characteristic) && length == 16) {
            return new Imu(unsignedInt(data), data.getShort(), data.getShort(), data.getShort(),
                    data.getShort(), data.getShort(), data.getShort());
        }
        if (POSITION.equals(characteristic) && length == 20) {
            long timestamp = unsignedInt(data);
            int latitude = data.getInt();
            int longitude = data.getInt();
            int altitude = data.getInt();
            int speed = Short.toUnsignedInt(data.getShort());
            int flags = Byte.toUnsignedInt(data.get());
            return new Position(timestamp, latitude, longitude, altitude, speed, flags & 0x0F,
                    Byte.toUnsignedInt(data.get()), (flags & 0x80) != 0);
        }
        if (GPS.equals(characteristic) && length == 20) {
            long timestamp = unsignedInt(data);
            int flags = data.getInt();
            return new Gps(timestamp, flags & Integer.MAX_VALUE, data.getInt(), data.getInt(),
                    unsignedInt(data), flags < 0);
        }
        if (LEAN.equals(characteristic) && length == 9) {
            return new Lean(unsignedInt(data), data.getShort(), data.getShort(),
                    Byte.toUnsignedInt(data.get()));
        }
        if (ENGINE.equals(characteristic) && length == 8) {
            return new Engine(unsignedInt(data), Short.toUnsignedInt(data.getShort()),
                    Byte.toUnsignedInt(data.get()), data.get() == 1);
        }
        if (VEHICLE.equals(characteristic) && length == 20) {
            return new Vehicle(unsignedInt(data), Short.toUnsignedInt(data.getShort()),
                    Byte.toUnsignedInt(data.get()), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), Short.toUnsignedInt(data.getShort()),
                    Short.toUnsignedInt(data.getShort()), Short.toUnsignedInt(data.getShort()),
                    Short.toUnsignedInt(data.getShort()), Byte.toUnsignedInt(data.get()));
        }
        if (GYRO_CALIBRATION.equals(characteristic) && length == 9) {
            return new GyroCalibration(unsignedInt(data), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), data.get() == 1);
        }
        if (BATTERY.equals(characteristic) && length == 7) {
            return new Battery(unsignedInt(data), Short.toUnsignedInt(data.getShort()), data.get() == 1);
        }
        if (FOC.equals(characteristic) && length == 15) {
            return new Foc(unsignedInt(data), data.get(), data.get(), data.get(),
                    data.getShort(), data.getShort(), data.getShort(), Byte.toUnsignedInt(data.get()), data.get() == 1);
        }
        if (CALIBRATION.equals(characteristic) && length == 11) {
            return new Calibration(unsignedInt(data), data.getShort(), data.getShort(),
                    data.getShort(), Byte.toUnsignedInt(data.get()));
        }
        throw new IllegalArgumentException("Unexpected BLE packet from " + characteristic
                + " (" + length + " bytes)");
    }

    private static long unsignedInt(ByteBuffer buffer) {
        return Integer.toUnsignedLong(buffer.getInt());
    }

    private static String row(String kind, long timestamp, int offset, long... readings) {
        var fields = new String[19];
        Arrays.fill(fields, "");
        fields[0] = kind;
        fields[1] = Long.toString(timestamp);
        for (int i = 0; i < readings.length; i++) {
            fields[offset + i] = Long.toString(readings[i]);
        }
        return String.join(",", fields);
    }
}
