package org.mt07.telmod;

/** Marks the next 100 ms of board time, starting with the next received sample. */
final class CaptureMarker {
    private static final long DURATION_MS = 100;
    private long latestTimestamp = -1;
    private long latestElapsed;
    private long start = Long.MIN_VALUE;
    private long end = Long.MIN_VALUE;
    private boolean pending;

    void request() {
        pending = true;
    }

    boolean onSample(long timestamp) {
        // A signed 32-bit difference unwraps uptime and preserves slightly reordered packets.
        int delta = latestTimestamp < 0 ? 0 : (int) (timestamp - latestTimestamp);
        long elapsed = latestElapsed + delta;
        if (latestTimestamp < 0 || delta > 0) {
            latestTimestamp = timestamp;
            latestElapsed = elapsed;
        }
        if (pending) {
            long nextEnd = elapsed + DURATION_MS;
            if (elapsed >= end || nextEnd <= start) {
                start = elapsed;
                end = nextEnd;
            } else {
                start = Math.min(start, elapsed);
                end = Math.max(end, nextEnd);
            }
            pending = false;
        }
        return elapsed >= start && elapsed < end;
    }
}
