package org.mt07.telmod;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.UUID;

/** Wire values from MT07-BLE, keeping the raw integer units in the capture. */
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

    record Battery(long timestamp, int millivolts, boolean valid) implements Sample {}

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
        if (GYRO_CALIBRATION.equals(characteristic) && length == 9) {
            return new GyroCalibration(unsignedInt(data), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), Byte.toUnsignedInt(data.get()),
                    Byte.toUnsignedInt(data.get()), data.get() == 1);
        }
        if (BATTERY.equals(characteristic) && length == 7) {
            return new Battery(unsignedInt(data), Short.toUnsignedInt(data.getShort()), data.get() == 1);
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
