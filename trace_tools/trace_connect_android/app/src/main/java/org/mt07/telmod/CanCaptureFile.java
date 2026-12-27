package org.mt07.telmod;

import java.io.BufferedWriter;
import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;

/** A SavvyCAN GVRET Native CSV written by the capture executor. */
final class CanCaptureFile implements Closeable {
    private static final String HEADER = "Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8";
    private static final String HEX = "0123456789ABCDEF";
    static final String SUFFIX = "-gvret.csv";

    final File file;
    private final BufferedWriter writer;
    private final StringBuilder rows = new StringBuilder(800);
    private int unflushedFrames;

    CanCaptureFile(File telemetry) throws IOException {
        String name = telemetry.getName();
        file = new File(telemetry.getParentFile(), name.substring(0, name.lastIndexOf('.')) + SUFFIX);
        writer = Files.newBufferedWriter(file.toPath(), StandardCharsets.US_ASCII,
                StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
        try {
            writer.write(HEADER);
            writer.write('\n');
            writer.flush();
        } catch (IOException error) {
            try {
                writer.close();
            } catch (IOException closeError) {
                error.addSuppressed(closeError);
            }
            try {
                Files.deleteIfExists(file.toPath());
            } catch (IOException cleanupError) {
                error.addSuppressed(cleanupError);
            }
            throw error;
        }
    }

    void append(CanPacket.Batch batch) throws IOException {
        rows.setLength(0);
        for (CanPacket.Frame frame : batch.frames()) {
            rows.append(frame.uptimeUs()).append(',');
            appendHex(frame.id(), 8);
            rows.append(',').append(frame.extended()).append(",Rx,0,").append(frame.payload().length);
            for (int i = 0; i < 8; i++) {
                rows.append(',');
                int value = i < frame.payload().length ? Byte.toUnsignedInt(frame.payload()[i]) : 0;
                appendHex(value, 2);
            }
            rows.append('\n');
        }
        writer.append(rows);
        unflushedFrames += batch.frames().size();
        if (unflushedFrames >= 120) {
            writer.flush();
            unflushedFrames = 0;
        }
    }

    private void appendHex(int value, int digits) {
        for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) {
            rows.append(HEX.charAt(value >>> shift & 0x0f));
        }
    }

    @Override public void close() throws IOException {
        writer.close();
    }
}
