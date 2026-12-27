package org.mt07.telmod;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

/** CAN notification from TurnScope-BLE, including the board's receive queue loss counter. */
final class CanPacket {
    static final UUID CHARACTERISTIC = UUID.fromString("4d740700-92b6-4ceb-91e2-9214783b0007");
    static final int MIN_MTU = 28;
    private static final int HEADER_BYTES = 4;
    private static final int FRAME_BYTES = 21;
    private static final int MAX_BATCH = 10;

    record Frame(long uptimeUs, int id, boolean extended, byte[] payload) {}
    record Batch(long dropped, List<Frame> frames) {}

    static Batch decode(byte[] payload) {
        int body = payload.length - HEADER_BYTES;
        if (body < 0 || body % FRAME_BYTES != 0 || body / FRAME_BYTES > MAX_BATCH) {
            throw new IllegalArgumentException("Invalid CAN packet size.");
        }
        var data = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN);
        long dropped = Integer.toUnsignedLong(data.getInt());
        var frames = new ArrayList<Frame>(body / FRAME_BYTES);
        while (data.hasRemaining()) {
            long timestamp = data.getLong();
            int wireId = data.getInt();
            int length = Byte.toUnsignedInt(data.get());
            boolean extended = wireId < 0;
            int id = wireId & Integer.MAX_VALUE;
            if (timestamp < 0 || length > 8 || id > (extended ? 0x1fffffff : 0x7ff)) {
                throw new IllegalArgumentException("Invalid Classic CAN frame.");
            }
            int next = data.position() + 8;
            byte[] bytes = new byte[length];
            data.get(bytes);
            data.position(next);
            frames.add(new Frame(timestamp, id, extended, bytes));
        }
        return new Batch(dropped, frames);
    }
}
