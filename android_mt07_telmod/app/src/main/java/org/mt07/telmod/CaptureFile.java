package org.mt07.telmod;

import java.io.BufferedWriter;
import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;
import java.util.Locale;

/** A recording on the capture executor. Flush periodically to keep the draft usable. */
final class CaptureFile implements Closeable {
    private static final DateTimeFormatter FILE_TIME =
            DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss-SSS", Locale.ROOT);
    final File file;
    private final BufferedWriter writer;
    private int rows;

    CaptureFile(File directory) throws IOException {
        if (!directory.isDirectory() && !directory.mkdirs()) {
            throw new IOException("Could not create the recordings folder");
        }
        file = new File(directory, "mt07-" + FILE_TIME.format(LocalDateTime.now()) + ".csv");
        writer = Files.newBufferedWriter(file.toPath(), StandardCharsets.UTF_8,
                java.nio.file.StandardOpenOption.CREATE_NEW, java.nio.file.StandardOpenOption.WRITE);
        try {
            writer.write(Telemetry.CSV_HEADER + ",marked");
            writer.newLine();
            writer.flush();
        } catch (IOException error) {
            try {
                writer.close();
            } catch (IOException closeError) {
                error.addSuppressed(closeError);
            }
            throw error;
        }
    }

    void append(Telemetry.Sample sample, boolean marked) throws IOException {
        writer.write(sample.csvRow());
        writer.write(marked ? ",1" : ",0");
        writer.newLine();
        if (++rows % 60 == 0) {
            writer.flush();
        }
    }

    @Override public void close() throws IOException {
        writer.close();
    }
}
