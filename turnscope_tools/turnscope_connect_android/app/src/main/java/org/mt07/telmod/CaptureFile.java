package org.mt07.telmod;

import java.io.BufferedWriter;
import java.io.BufferedOutputStream;
import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;
import java.util.Locale;

/** A recording on the capture executor. Flush periodically to keep the draft usable. */
final class CaptureFile implements Closeable {
    private static final DateTimeFormatter FILE_TIME =
            DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss-SSS", Locale.ROOT);
    static final byte[] BINARY_HEADER = {'M', 'T', '0', '7', 'L', 'O', 'G', 1};
    static final int MARKED = 0x80;
    final File file;
    private final BufferedWriter writer;
    private final OutputStream binary;
    private int rows;

    CaptureFile(File directory, boolean compact) throws IOException {
        this(directory, compact, "turnscope-");
    }

    CaptureFile(File directory, boolean compact, String prefix) throws IOException {
        if (!directory.isDirectory() && !directory.mkdirs()) {
            throw new IOException("Could not create the recordings folder");
        }
        file = new File(directory, prefix + FILE_TIME.format(LocalDateTime.now())
                + (compact ? ".mt07" : ".csv"));
        binary = compact ? new BufferedOutputStream(Files.newOutputStream(file.toPath(),
                StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE)) : null;
        writer = compact ? null : Files.newBufferedWriter(file.toPath(), StandardCharsets.UTF_8,
                StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
        try {
            if (binary != null) {
                binary.write(BINARY_HEADER);
                binary.flush();
            } else {
                writer.write(Telemetry.CSV_HEADER + ",marked");
                writer.newLine();
                writer.flush();
            }
        } catch (IOException error) {
            try {
                close();
            } catch (IOException closeError) {
                error.addSuppressed(closeError);
            }
            throw error;
        }
    }

    void append(Telemetry.Packet packet, boolean marked) throws IOException {
        boolean flush = ++rows % 60 == 0;
        if (binary != null) {
            binary.write(packet.tag() | (marked ? MARKED : 0));
            binary.write(packet.payload());
            if (flush) {
                binary.flush();
            }
        } else if (packet.sample() instanceof Telemetry.ReplaySample sample) {
            writer.write(sample.csvRow());
            writer.write(marked ? ",1" : ",0");
            writer.newLine();
            if (flush) {
                writer.flush();
            }
        }
    }

    @Override public void close() throws IOException {
        if (binary != null) {
            binary.close();
        } else {
            writer.close();
        }
    }
}
