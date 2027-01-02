package org.mt07.telmod;

import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.UUID;

/** Time index for the lean and position packets in a MotoLog v1 recording. */
final class ReplayLog {
    private static final int STALE_MS = 2_000;
    private static final int MARK_WINDOW_MS = 100;
    private static final int MAX_ROUTE_POINTS = 4_096;
    private static final int IMU = 2;
    private static final int POSITION = 3;
    private static final int LEAN = 4;
    private static final int GPS = 5;
    private static final int CALIBRATION = 6;
    private static final int ENGINE = 8;
    private static final int VEHICLE = 12;

    // Keep wire payloads in packed arrays so long recordings do not allocate one object per sample.
    private static final class Track {
        final UUID characteristic;
        final int width;
        int[] times = new int[256];
        byte[] packets;
        int size;

        Track(UUID characteristic, int width) {
            this.characteristic = characteristic;
            this.width = width;
            packets = new byte[times.length * width];
        }

        void append(int time, byte[] payload) throws IOException {
            if (size != 0 && time < times[size - 1]) {
                throw new IOException("Timestamps moved backwards within a recorded stream.");
            }
            if (size == times.length) {
                int capacity = size + size / 2;
                times = Arrays.copyOf(times, capacity);
                packets = Arrays.copyOf(packets, capacity * width);
            }
            times[size] = time;
            System.arraycopy(payload, 0, packets, size * width, width);
            size++;
        }

        Telemetry.Sample sampleAt(int time) {
            return sampleAt(time, STALE_MS);
        }

        Telemetry.Sample sampleAt(int time, int staleMs) {
            int index = indexAt(time, staleMs);
            return index < 0 ? null : sample(index);
        }

        int indexAt(int time, int staleMs) {
            int low = 0;
            int high = size;
            while (low < high) {
                int mid = low + (high - low) / 2;
                if (times[mid] <= time) {
                    low = mid + 1;
                } else {
                    high = mid;
                }
            }
            int index = low - 1;
            return index < 0 || (long) time - times[index] > staleMs ? -1 : index;
        }

        Telemetry.Sample sample(int index) {
            return Telemetry.decode(characteristic, packets, index * width, width);
        }
    }

    private final Track lean;
    private final Track position;
    private final Track engine;
    private final Track vehicle;
    private RideMetrics metrics;
    String channels;
    String summary() {
        int seconds = durationMs / 1000;
        return String.format(java.util.Locale.ROOT, "%02d:%02d:%02d   ·   %d markers%s\n%s\n%s",
                seconds / 3600, seconds / 60 % 60, seconds % 60, markerTimes.size(),
                partial ? "   ·   Incomplete" : "", channels, metrics.summary());
    }
    private final int origin;
    final int durationMs;
    final boolean partial;
    final List<Integer> markerTimes;
    final List<Telemetry.Position> route;

    private ReplayLog(Track lean, Track position, Track engine, Track vehicle, int origin, int durationMs, boolean partial,
                      List<Integer> markers, List<Integer> unmarkedNearEvents) {
        this.lean = lean;
        this.position = position;
        this.engine = engine;
        this.vehicle = vehicle;
        this.origin = origin;
        this.durationMs = durationMs;
        this.partial = partial;
        markerTimes = markerEvents(markers, unmarkedNearEvents);
        route = buildRoute(position);
    }

    static ReplayLog read(InputStream source) throws IOException {
        Track lean = new Track(Telemetry.LEAN, 9);
        Track position = new Track(Telemetry.POSITION, 20);
        Track engine = new Track(Telemetry.ENGINE, 8);
        Track vehicle = new Track(Telemetry.VEHICLE, 20);
        List<Integer> markers = new ArrayList<>();
        List<Integer> unmarkedNearEvents = new ArrayList<>();
        long latestMark = Long.MIN_VALUE / 2;
        RideMetrics stats = new RideMetrics();
        java.util.Set<Integer> tags = new java.util.TreeSet<>();
        int origin = 0;
        long latest = 0;
        int latestStamp = 0;
        boolean hasTime = false;
        boolean partial = false;
        byte[] payload = new byte[20];
        ByteBuffer data = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN);
        var input = new DataInputStream(new BufferedInputStream(source, 64 * 1024));
        byte[] header = new byte[CaptureFile.BINARY_HEADER.length];
        try {
            input.readFully(header);
        } catch (EOFException error) {
            throw new IOException("This file is missing the MotoLog recording header.", error);
        }
        if (!Arrays.equals(header, CaptureFile.BINARY_HEADER)) {
            throw new IOException("Choose a MotoLog v1 (.mlog) recording.");
        }
        for (int tag; (tag = input.read()) != -1; ) {
            if (Thread.currentThread().isInterrupted()) {
                throw new InterruptedIOException();
            }
            int kind = tag & ~CaptureFile.MARKED;
            int width = switch (kind) {
                case IMU -> 16;
                case POSITION -> position.width;
                case LEAN -> lean.width;
                case GPS -> 20;
                case CALIBRATION -> 11;
                case ENGINE -> engine.width;
                case VEHICLE -> vehicle.width;
                default -> throw new IOException("Unexpected packet type in the MotoLog recording.");
            };
            try {
                input.readFully(payload, 0, width);
            } catch (EOFException error) {
                partial = true;
                break;
            }
            tags.add(kind);
            boolean marked = (tag & CaptureFile.MARKED) != 0;
            // A capture may begin with a snapshot from a calibration done before recording.
            if (kind == CALIBRATION && !marked) {
                continue;
            }
            int stamp = data.getInt(0);
            if (!hasTime) {
                latestStamp = stamp;
                hasTime = true;
            }
            int delta = stamp - latestStamp; // Signed subtraction also unwraps the 32-bit uptime.
            long time = latest + delta;
            long first = Math.min(origin, time);
            if (Math.max(latest, time) - first > Integer.MAX_VALUE) {
                throw new IOException("The recording is too long to replay.");
            }
            origin = (int) first;
            if (delta > 0) {
                latest = time;
                latestStamp = stamp;
            }
            if (kind == LEAN || kind == POSITION || kind == VEHICLE) {
                Track track = kind == LEAN ? lean : kind == POSITION ? position : vehicle;
                stats.observe(Telemetry.decode(track.characteristic, payload, 0, track.width));
            }
            if (kind == LEAN) {
                lean.append((int) time, payload);
            } else if (kind == POSITION) {
                position.append((int) time, payload);
            } else if (kind == ENGINE) {
                engine.append((int) time, payload);
            } else if (kind == VEHICLE) {
                vehicle.append((int) time, payload);
            }
            if (marked) {
                markers.add((int) time);
                latestMark = Math.max(latestMark, time);
            } else if (Math.abs(time - latestMark) < MARK_WINDOW_MS) {
                unmarkedNearEvents.add((int) time);
            }
        }
        if (lean.size == 0 && position.size == 0) {
            throw new IOException("This recording has no lean or GPS position samples.");
        }
        ReplayLog result = new ReplayLog(lean, position, engine, vehicle, origin, (int) (latest - origin), partial,
                markers, unmarkedNearEvents);
        result.metrics = stats;
        List<String> names = new ArrayList<>();
        for (int tag : tags) names.add(switch (tag) {
            case IMU -> "IMU"; case POSITION -> "Position"; case LEAN -> "Attitude";
            case GPS -> "GNSS"; case CALIBRATION -> "Mount"; case ENGINE -> "Engine"; default -> "CAN";
        });
        result.channels = String.join(" / ", names);
        return result;
    }

    Telemetry.Frame at(int playbackTimeMs) {
        int time = Math.max(0, Math.min(durationMs, playbackTimeMs)) + origin;
        int vehicleIndex = vehicle.indexAt(time, 1000);
        return new Telemetry.Frame((Telemetry.Position) position.sampleAt(time), (Telemetry.Lean) lean.sampleAt(time),
                (Telemetry.Engine) engine.sampleAt(time, 1000),
                vehicleIndex < 0 ? null : (Telemetry.Vehicle) vehicle.sample(vehicleIndex));
    }

    boolean hasLean() {
        return lean.size != 0;
    }
    boolean hasEngine() { return engine.size != 0; }
    boolean hasVehicle() { return vehicle.size != 0; }

    private List<Integer> markerEvents(List<Integer> samples, List<Integer> unmarked) {
        Collections.sort(samples);
        Collections.sort(unmarked);
        var events = new ArrayList<Integer>();
        long last = Long.MIN_VALUE / 2;
        int nextUnmarked = 0;
        for (int time : samples) {
            while (nextUnmarked < unmarked.size() && unmarked.get(nextUnmarked) <= last) {
                nextUnmarked++;
            }
            // An unmarked sample between two marks separates nearby taps.
            if (time - last >= MARK_WINDOW_MS
                    || (nextUnmarked < unmarked.size() && unmarked.get(nextUnmarked) < time)) {
                events.add(time - origin);
            }
            last = time;
        }
        return events;
    }

    private static List<Telemetry.Position> buildRoute(Track positions) {
        var path = new ArrayList<Telemetry.Position>();
        int stride = Math.max(1, (positions.size - 1) / MAX_ROUTE_POINTS + 1);
        long last = Long.MIN_VALUE / 2;
        int lastAdded = -stride;
        boolean segmentBroken = false;
        for (int index = 0; index < positions.size; index++) {
            var sample = (Telemetry.Position) positions.sample(index);
            int time = positions.times[index];
            segmentBroken |= !sample.valid() || time - last > STALE_MS;
            last = time;
            if (sample.valid() && (index - lastAdded >= stride || index == positions.size - 1)) {
                if (segmentBroken && !path.isEmpty()) {
                    path.add(null);
                }
                path.add(sample);
                lastAdded = index;
                segmentBroken = false;
            }
        }
        return path;
    }
}
