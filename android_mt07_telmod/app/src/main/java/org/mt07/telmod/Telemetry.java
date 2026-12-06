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
    static final UUID GPS = UUID.fromString(UUID_PREFIX + "0005");
    static final String CSV_HEADER = "kind,timestamp_ms,ax_raw,ay_raw,az_raw,gx_raw,gy_raw,gz_raw,"
            + "gps_epoch_ms,north_mm_s,east_mm_s,speed_accuracy_mm_s,position_valid,"
            + "latitude_e7,longitude_e7,altitude_mm,ground_speed_cm_s,fix_type,satellites";

    interface Sample {
        long timestamp();
        String csvRow();
    }

    record Imu(long timestamp, int ax, int ay, int az, int gx, int gy, int gz) implements Sample {
        @Override public String csvRow() {
            return row("imu", timestamp, 2, ax, ay, az, gx, gy, gz);
        }
    }

    record Position(long timestamp, int latitude, int longitude, int altitude, int speed,
                    int fix, int satellites, boolean valid) implements Sample {
        @Override public String csvRow() {
            return row("position", timestamp, 12, valid ? 1 : 0,
                    latitude, longitude, altitude, speed, fix, satellites);
        }
    }

    record Gps(long timestamp, long epoch, int north, int east, long accuracy,
               boolean valid) implements Sample {
        @Override public String csvRow() {
            return row("gps", timestamp, 8, epoch, north, east, accuracy, valid ? 1 : 0);
        }
    }

    static Sample decode(UUID characteristic, byte[] payload) {
        if (IMU.equals(characteristic) && payload.length == 16) {
            var data = littleEndian(payload);
            return new Imu(unsignedInt(data), data.getShort(), data.getShort(), data.getShort(),
                    data.getShort(), data.getShort(), data.getShort());
        }
        if (POSITION.equals(characteristic) && payload.length == 20) {
            var data = littleEndian(payload);
            long timestamp = unsignedInt(data);
            int latitude = data.getInt();
            int longitude = data.getInt();
            int altitude = data.getInt();
            int speed = Short.toUnsignedInt(data.getShort());
            int flags = Byte.toUnsignedInt(data.get());
            return new Position(timestamp, latitude, longitude, altitude, speed, flags & 0x0F,
                    Byte.toUnsignedInt(data.get()), (flags & 0x80) != 0);
        }
        if (GPS.equals(characteristic) && payload.length == 20) {
            var data = littleEndian(payload);
            long timestamp = unsignedInt(data);
            int flags = data.getInt();
            return new Gps(timestamp, flags & Integer.MAX_VALUE, data.getInt(), data.getInt(),
                    unsignedInt(data), flags < 0);
        }
        throw new IllegalArgumentException("Unexpected BLE packet from " + characteristic
                + " (" + payload.length + " bytes)");
    }

    private static ByteBuffer littleEndian(byte[] payload) {
        return ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN);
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
