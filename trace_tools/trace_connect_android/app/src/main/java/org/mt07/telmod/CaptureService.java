package org.mt07.telmod;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Binder;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.Locale;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

/** Owns the BLE link and the capture independently of the visible activity. */
public final class CaptureService extends Service implements BleLink.Listener {
    static final String CONNECT = "org.mt07.telmod.CONNECT";
    static final String EXTRA_SOURCE = "org.mt07.telmod.SOURCE";
    private static final String DISCONNECT = "org.mt07.telmod.DISCONNECT";
    private static final String STOP_RECORDING = "org.mt07.telmod.STOP_RECORDING";
    private static final String CHANNEL = "telemetry_capture";
    private static final int NOTIFICATION_ID = 1;
    private static final long WAKE_TIMEOUT_MS = 60 * 60 * 1_000L;

    record State(String linkStatus, boolean linkActive, boolean canRecord, String captureStatus,
                 boolean recording, boolean captureBusy,
                 Telemetry.Imu imu, long imuReceived, Telemetry.Position position,
                 long positionReceived, Telemetry.Gps gps, long gpsReceived,
                 BleLink.Source source, int linkGeneration,
                 Telemetry.Lean lean, long leanReceived, boolean canCalibrate,
                 Telemetry.Engine engine, long engineReceived,
                 Telemetry.Vehicle vehicle, long vehicleReceived,
                 Telemetry.Battery battery, long batteryReceived,
                 boolean canCalibrateGyro, String gyroCalibrationStatus,
                 boolean canCalibrateFoc, String focCalibrationStatus,
                 String calibrationStatus, boolean linkReady, boolean canCaptureCan,
                 String canStatus, TelemetrySession.Report report, boolean canUpdate) {}

    private static final class Recording {
        final CaptureFile file;
        final CanCaptureFile can;
        // Serialize marker requests and packet timestamps on the service monitor.
        final CaptureMarker marker = new CaptureMarker();
        boolean canSubscribed;
        boolean canSubscriptionFailed;
        long canFrames;
        long canDrops;
        // Only the capture executor accesses these counters and flags.
        int rowsWritten;
        long canFramesWritten;
        boolean failed;

        Recording(CaptureFile file, CanCaptureFile can) {
            this.file = file;
            this.can = can;
        }

        static Recording open(File directory, BleLink.Source source, boolean captureCan) throws IOException {
            String prefix = switch (source) {
                case LEAN -> "trace-";
                case BLETEST -> "trace-bletest-";
                case SIMULATOR -> "trace-simulator-";
            };
            CaptureFile telemetry = new CaptureFile(directory, source != BleLink.Source.SIMULATOR, prefix);
            try {
                return new Recording(telemetry, captureCan ? new CanCaptureFile(telemetry.file) : null);
            } catch (IOException error) {
                try {
                    telemetry.close();
                } catch (IOException closeError) {
                    error.addSuppressed(closeError);
                }
                try {
                    Files.deleteIfExists(telemetry.file.toPath());
                } catch (IOException cleanupError) {
                    error.addSuppressed(cleanupError);
                }
                throw error;
            }
        }

        void close() {
            try {
                file.close();
            } catch (IOException error) {
                failed = true;
            }
            if (can != null) {
                try {
                    can.close();
                } catch (IOException error) {
                    failed = true;
                }
            }
        }
    }

    @FunctionalInterface
    private interface CaptureWrite {
        void run() throws IOException;
    }

    final class LocalBinder extends Binder {
        CaptureService service() {
            return CaptureService.this;
        }
    }

    private final LocalBinder binder = new LocalBinder();
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService disk = Executors.newSingleThreadExecutor();
    private final AtomicInteger pendingRows = new AtomicInteger();
    private final Runnable renewWakeLock = this::holdCpuForCapture;
    private BleLink ble;
    private NotificationManager notifications;
    private PowerManager.WakeLock wakeLock;
    private boolean foreground;
    private boolean destroyed;
    private String linkStatus = "Disconnected";
    private boolean linkActive;
    private boolean linkReady;
    private BleLink.Source source = BleLink.Source.LEAN;
    private boolean canRecord;
    private int linkGeneration;
    private String captureStatus = "Connect to start recording.";
    private boolean captureBusy;
    private Recording recording;
    private int captureRows;
    private TelemetrySession session = new TelemetrySession();
    private Telemetry.GyroCalibration gyroCalibration;
    private Telemetry.Foc focCalibration;
    private boolean focRequested;
    private String focMessage;
    private final Runnable focTimeout = () -> {
        focRequested = false;
        focMessage = "The board did not confirm FOC. Try again or reconnect.";
    };
    private boolean gyroRequested;
    private String gyroMessage;
    private final Runnable gyroTimeout = () -> {
        gyroRequested = false;
        gyroMessage = "The board did not confirm gyro calibration. Try again or reconnect.";
    };
    private Telemetry.Packet calibrationPacket;
    private boolean calibrationRequested;
    private String calibrationMessage;
    private final Runnable calibrationTimeout = () -> {
        calibrationRequested = false;
        calibrationMessage = "The board did not confirm calibration. Try again or reconnect.";
    };

    @Override public void onCreate() {
        super.onCreate();
        ble = new BleLink(this, this);
        notifications = getSystemService(NotificationManager.class);
        var channel = new NotificationChannel(CHANNEL, "BLE telemetry capture",
                NotificationManager.IMPORTANCE_LOW);
        notifications.createNotificationChannel(channel);
        wakeLock = getSystemService(PowerManager.class)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "mt07:telemetry_capture");
        wakeLock.setReferenceCounted(false);
    }

    @Override public IBinder onBind(Intent intent) {
        return binder;
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent == null ? null : intent.getAction();
        if (CONNECT.equals(action)) {
            if (!foreground) {
                String selected = intent.getStringExtra(EXTRA_SOURCE);
                connectInForeground(selected == null ? BleLink.Source.LEAN
                        : BleLink.Source.valueOf(selected));
            }
        } else if (DISCONNECT.equals(action)) {
            disconnect();
        } else if (STOP_RECORDING.equals(action)) {
            stopRecording("Recording saved.");
            stopForegroundWhenIdle();
        } else {
            stopForegroundWhenIdle();
        }
        return START_NOT_STICKY;
    }

    @SuppressLint("MissingPermission")
    private void connectInForeground(BleLink.Source selected) {
        source = selected;
        linkStatus = "Connecting to " + selected.displayName + "…";
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                startForeground(NOTIFICATION_ID, notification(),
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            } else {
                startForeground(NOTIFICATION_ID, notification());
            }
            foreground = true;
            BluetoothManager manager = getSystemService(BluetoothManager.class);
            BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
            if (adapter == null || !adapter.isEnabled()) {
                ble.stop("Turn on Bluetooth to connect.");
                return;
            }
            ble.start(adapter, selected);
        } catch (IllegalStateException | SecurityException error) {
            ble.stop("Could not start the Bluetooth service. Check Nearby devices permissions.");
        }
    }

    Firmware updater(android.app.Activity host) {
        return canMaintain()
            ? ble.updater(host) : null;
    }

    void disconnect() {
        ble.stop("Disconnected");
    }

    @Override public synchronized void onState(String status, boolean active, boolean ready, boolean replayAvailable) {
        linkStatus = status;
        linkActive = active;
        linkReady = ready;
        canRecord = ready && (source == BleLink.Source.LEAN || replayAvailable);
        if (!active) {
            linkGeneration++;
            session = new TelemetrySession();
            gyroCalibration = null;
            focCalibration = null;
            focRequested = false;
            focMessage = null;
            main.removeCallbacks(focTimeout);
            gyroRequested = false;
            gyroMessage = null;
            main.removeCallbacks(gyroTimeout);
            calibrationPacket = null;
            calibrationRequested = false;
            calibrationMessage = null;
            main.removeCallbacks(calibrationTimeout);
            stopRecording("Connection closed · recording saved.");
        }
        updateNotification();
        stopForegroundWhenIdle();
    }

    @Override public synchronized void onPacket(Telemetry.Packet packet) {
        Telemetry.Sample sample = packet.sample();
        session.accept(sample, SystemClock.elapsedRealtime());
        if (sample instanceof Telemetry.Battery) {
            return;
        } else if (sample instanceof Telemetry.GyroCalibration status) {
            gyroCalibration = status;
            gyroRequested = false;
            gyroMessage = null;
            main.removeCallbacks(gyroTimeout);
            return;
        } else if (sample instanceof Telemetry.Foc status) {
            focCalibration = status;
            focRequested = false;
            focMessage = null;
            main.removeCallbacks(focTimeout);
            return;
        } else if (sample instanceof Telemetry.Calibration) {
            calibrationPacket = packet;
            calibrationRequested = false;
            calibrationMessage = null;
            main.removeCallbacks(calibrationTimeout);
        }

        Recording current = recording;
        if (current == null) {
            return;
        }
        append(current, packet, current.marker.onSample(sample.timestamp()));
    }

    private void append(Recording current, Telemetry.Packet packet, boolean marked) {
        if (submitWrite(current, () -> {
            current.file.append(packet, marked);
            current.rowsWritten++;
        })) {
            captureRows++;
        }
    }

    @Override public synchronized void onCanBatch(CanPacket.Batch batch) {
        Recording current = recording;
        if (current == null || !current.canSubscribed) {
            return;
        }
        current.canDrops = batch.dropped();
        int frames = batch.frames().size();
        if (frames != 0 && submitWrite(current, () -> {
            current.can.append(batch);
            current.canFramesWritten += frames;
        })) {
            current.canFrames += frames;
        }
    }

    @Override public synchronized void onCanSubscription(boolean enabled, boolean success) {
        Recording current = recording;
        if (enabled && current != null && current.can != null) {
            current.canSubscribed = success;
            current.canSubscriptionFailed = !success;
        }
    }

    private boolean submitWrite(Recording current, CaptureWrite write) {
        if (pendingRows.get() >= 1024) {
            main.post(() -> {
                if (recording == current) stopRecording("Storage is too slow. The partial recording is available.");
            });
            return false;
        }
        pendingRows.incrementAndGet();
        disk.execute(() -> {
            try {
                if (!current.failed) {
                    write.run();
                }
            } catch (IOException error) {
                current.failed = true;
                main.post(() -> {
                    if (recording == current) {
                        stopRecording("Write failed. The partial recording is available.");
                    }
                });
            } finally {
                pendingRows.decrementAndGet();
            }
        });
        return true;
    }

    private boolean calibrationBusy() {
        return calibrationRequested || gyroRequested || focRequested ||
                (calibrationPacket != null && ((Telemetry.Calibration) calibrationPacket.sample()).inProgress()) ||
                (gyroCalibration != null && gyroCalibration.inProgress()) ||
                (focCalibration != null && focCalibration.inProgress());
    }

    private boolean canMaintain() {
        return source == BleLink.Source.LEAN && linkReady && recording == null && !captureBusy
                && !calibrationBusy() && !ble.updating();
    }

    private boolean canCalibrate() {
        return canMaintain() && ble.canCalibrate();
    }

    private boolean canCalibrateGyro() {
        return canMaintain() && ble.canCalibrateGyro();
    }

    private boolean canCalibrateFoc() {
        return canMaintain() && ble.canCalibrateFoc() && gyroCalibration != null &&
                gyroCalibration.trimApplied();
    }

    void requestFocCalibration() {
        if (!canCalibrateFoc()) return;
        focRequested = ble.requestFocCalibration();
        focMessage = focRequested ? "Waiting for the board…" : "Could not send FOC request.";
        if (focRequested) main.postDelayed(focTimeout, 8_000);
    }

    void requestGyroCalibration() {
        if (!canCalibrateGyro()) {
            return;
        }
        gyroRequested = ble.requestGyroCalibration();
        gyroMessage = gyroRequested ? "Waiting for the board…"
                : "Could not send gyro calibration. Reconnect and try again.";
        if (gyroRequested) {
            main.postDelayed(gyroTimeout, 8_000);
        }
    }

    void requestCalibration() {
        if (!canCalibrate()) {
            return;
        }
        calibrationRequested = ble.requestCalibration();
        calibrationMessage = calibrationRequested ? "Waiting for the board…"
                : "Could not send calibration. Reconnect and try again.";
        if (calibrationRequested) {
            main.postDelayed(calibrationTimeout, 8_000);
        }
    }

    @Override public void onCalibrationWrite(UUID characteristic, boolean accepted) {
        if (Telemetry.FOC.equals(characteristic)) {
            if (!accepted && focRequested) {
                focRequested = false;
                main.removeCallbacks(focTimeout);
                focMessage = "The board declined FOC. Perform CRT first and keep the module level and still.";
            }
            return;
        }
        if (Telemetry.GYRO_CALIBRATION.equals(characteristic)) {
            if (!accepted && gyroRequested) {
                gyroRequested = false;
                main.removeCallbacks(gyroTimeout);
                gyroMessage = "The board declined gyro calibration. Check that it is ready.";
            }
            return;
        }
        if (!accepted && calibrationRequested) {
            calibrationRequested = false;
            main.removeCallbacks(calibrationTimeout);
            calibrationMessage = "The board declined calibration. Check that it is ready.";
        }
    }

    private String calibrationStatus() {
        if (calibrationMessage != null) {
            return calibrationMessage;
        }
        if (calibrationPacket == null) {
            return linkReady && !ble.canCalibrate()
                    ? "Update the board firmware to enable calibration from the app."
                    : "Hold the motorcycle upright and still.";
        }
        var status = (Telemetry.Calibration) calibrationPacket.sample();
        String offsets = String.format(Locale.ROOT, "Roll %+.2f°, pitch %+.2f°, yaw %+.2f°",
                status.roll() / 100.0, status.pitch() / 100.0, status.yaw() / 100.0);
        return switch (status.state()) {
            case 1 -> "Measuring. Keep the motorcycle upright and still.";
            case 2 -> "Offsets applied. Waiting for the lean filter to initialize.\n" + offsets;
            case 3 -> "Calibration complete.\n" + offsets;
            case 4 -> "Calibration rejected. Hold the motorcycle still and try again.\n" + offsets;
            default -> "Current mounting offsets\n" + offsets;
        };
    }

    private String gyroCalibrationStatus() {
        if (gyroMessage != null) {
            return gyroMessage;
        }
        if (gyroCalibration == null) {
            return linkReady && !ble.canCalibrateGyro()
                    ? "Update the board firmware to enable gyro calibration."
                    : "Park the motorcycle and switch off the engine.";
        }
        String trim = gyroCalibration.trimApplied()
                ? String.format(Locale.ROOT, "\nTrim X/Y/Z: %02X / %02X / %02X",
                        gyroCalibration.x(), gyroCalibration.y(), gyroCalibration.z()) : "";
        return switch (gyroCalibration.state()) {
            case 1 -> "Checking that the motorcycle is stationary.";
            case 2 -> "Gyroscope retrimming. Keep the motorcycle still.";
            case 3 -> "Gyro calibration saved to ESP32 flash." + trim;
            case 4 -> "Gyro calibration failed. Hold the motorcycle still and try again." + trim;
            case 5 -> "Saved gyro calibration restored." + trim;
            default -> "Factory gyro trim. Calibrate with the motorcycle stationary.";
        };
    }

    private String focCalibrationStatus() {
        if (focMessage != null) return focMessage;
        if (focCalibration == null) {
            return linkReady && !ble.canCalibrateFoc()
                    ? "Update the board firmware to enable FOC."
                    : "Perform CRT first. Keep the module stationary and truly level.";
        }
        String offsets = focCalibration.applied() ? String.format(Locale.ROOT,
                "\nAccel offsets: %d / %d / %d\nGyro offsets: %d / %d / %d",
                focCalibration.ax(), focCalibration.ay(), focCalibration.az(),
                focCalibration.gx(), focCalibration.gy(), focCalibration.gz()) : "";
        return switch (focCalibration.state()) {
            case 1 -> "Checking stationarity and level.";
            case 2 -> "Running FOC. Keep the module entirely still and level.";
            case 3 -> "FOC saved to ESP32 NVS." + offsets;
            case 4 -> "FOC rejected or failed. Check level and motion." + offsets;
            case 5 -> "Saved FOC restored." + offsets;
            case 6 -> "Perform CRT before FOC.";
            default -> "FOC pending. Place the module on a truly level, stationary surface.";
        };
    }

    // The fast path never formats calibration details or touches the disk queue.
    synchronized Telemetry.Frame frame() {
        long now = SystemClock.elapsedRealtime();
        return new Telemetry.Frame(
                linkReady && now - session.received(Telemetry.Position.class) <= 2000 ? session.get(Telemetry.Position.class) : null,
                linkReady && now - session.received(Telemetry.Lean.class) <= 2000 ? session.get(Telemetry.Lean.class) : null,
                linkReady && now - session.received(Telemetry.Engine.class) <= 1000 ? session.get(Telemetry.Engine.class) : null,
                linkReady && now - session.received(Telemetry.Vehicle.class) <= 1000 ? session.get(Telemetry.Vehicle.class) : null);
    }

    synchronized State state() {
        long now = SystemClock.elapsedRealtime();
        String detail = recording == null ? captureStatus
                : String.format(Locale.ROOT, "● Recording   %s   ·   %,d packets", session.clock(now), captureRows);
        return new State(linkStatus, linkActive, canRecord && !calibrationBusy() && !ble.updating(), detail,
                recording != null, captureBusy,
                session.get(Telemetry.Imu.class), session.received(Telemetry.Imu.class),
                session.get(Telemetry.Position.class), session.received(Telemetry.Position.class),
                session.get(Telemetry.Gps.class), session.received(Telemetry.Gps.class),
                source, linkGeneration, session.get(Telemetry.Lean.class), session.received(Telemetry.Lean.class),
                canCalibrate(), session.get(Telemetry.Engine.class), session.received(Telemetry.Engine.class),
                session.get(Telemetry.Vehicle.class), session.received(Telemetry.Vehicle.class),
                session.get(Telemetry.Battery.class), session.received(Telemetry.Battery.class),
                canCalibrateGyro(), gyroCalibrationStatus(), canCalibrateFoc(), focCalibrationStatus(),
                calibrationStatus(),
                linkReady, linkReady && ble.canCaptureCan(), canStatus(),
                session.report(now, linkReady, source == BleLink.Source.LEAN, ble.hasVehicle(), ble.hasEngine(), ble.hasGps()), canMaintain());
    }

    private String canStatus() {
        if (recording == null || recording.can == null) {
            return "";
        }
        if (recording.canSubscriptionFailed) {
            return "Could not start CAN capture. Telemetry recording is active.";
        }
        if (!recording.canSubscribed) {
            return "Starting CAN capture…";
        }
        return String.format(Locale.ROOT, "%,d CAN frames · %,d board queue drops",
                recording.canFrames, recording.canDrops);
    }

    static File[] savedCaptures(Context context) {
        return captureDirectory(context).listFiles(
                (directory, name) -> name.startsWith("trace-")
                        && (name.endsWith(".csv") || name.endsWith(".mlog")));
    }

    private static File captureDirectory(Context context) {
        return new File(context.getFilesDir(), "recordings");
    }

    void startRecording(boolean captureCan) {
        if (!foreground || !canRecord || calibrationBusy() || ble.updating() || captureBusy || recording != null) {
            return;
        }
        if (captureCan && (source != BleLink.Source.BLETEST || !ble.canCaptureCan())) {
            captureStatus = "CAN is unavailable. Update bletest firmware or turn off CAN capture.";
            return;
        }
        captureBusy = true;
        captureStatus = "Starting recording…";
        int generation = linkGeneration;
        BleLink.Source recordingSource = source;
        holdCpuForCapture();
        updateNotification();
        disk.execute(() -> {
            try {
                Recording opened = Recording.open(captureDirectory(this), recordingSource, captureCan);
                main.post(() -> finishOpening(opened, generation));
            } catch (IOException error) {
                main.post(() -> finishCapture("Could not start recording."));
            }
        });
    }

    synchronized boolean markEvent() {
        if (recording == null) {
            return false;
        }
        recording.marker.request();
        return true;
    }

    private synchronized void finishOpening(Recording opened, int generation) {
        if (destroyed || !canRecord || generation != linkGeneration) {
            // The file only contains the header. The session ended before any samples were queued.
            opened.close();
            try {
                Files.deleteIfExists(opened.file.file.toPath());
                if (opened.can != null) {
                    Files.deleteIfExists(opened.can.file.toPath());
                }
            } catch (IOException ignored) {
                // A failed cleanup leaves an empty draft available to the user.
            }
            finishCapture("Connect to a telemetry source to record.");
            return;
        }
        session.start(SystemClock.elapsedRealtime());
        recording = opened;
        captureBusy = false;
        captureRows = 0;
        if (source == BleLink.Source.LEAN && calibrationPacket != null) {
            append(recording, calibrationPacket, false);
        }
        if (opened.can != null) {
            ble.setCanCapture(true);
        }
        updateNotification();
    }

    synchronized void stopRecording(String message) {
        Recording current = recording;
        if (current == null) {
            return;
        }
        recording = null;
        captureBusy = true;
        if (current.can != null) {
            ble.setCanCapture(false);
        }
        captureStatus = "Saving recording…";
        updateNotification();
        disk.execute(() -> {
            current.close();
            String detail = current.failed ? "Write failed. The partial recording is available." : message;
            String result = String.format(Locale.ROOT, "%s %,d samples saved.", detail, current.rowsWritten);
            String canResult = current.can == null ? "" : current.canSubscriptionFailed
                    ? " CAN subscription failed."
                    : String.format(Locale.ROOT, " %,d CAN frames saved, %,d board queue drops.",
                            current.canFramesWritten, current.canDrops);
            main.post(() -> finishCapture(result + canResult));
        });
    }

    private void finishCapture(String message) {
        captureBusy = false;
        captureStatus = message;
        releaseWakeLock();
        if (!destroyed) {
            updateNotification();
            stopForegroundWhenIdle();
        }
    }

    private void holdCpuForCapture() {
        main.removeCallbacks(renewWakeLock);
        if (wakeLock.isHeld()) {
            wakeLock.release();
        }
        wakeLock.acquire(WAKE_TIMEOUT_MS);
        main.postDelayed(renewWakeLock, WAKE_TIMEOUT_MS / 2);
    }

    private void releaseWakeLock() {
        main.removeCallbacks(renewWakeLock);
        if (wakeLock.isHeld()) {
            wakeLock.release();
        }
    }

    private Notification notification() {
        var openApp = PendingIntent.getActivity(this, 0,
                new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
                PendingIntent.FLAG_IMMUTABLE);
        var builder = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(R.drawable.ic_stat_telemetry)
                .setContentTitle(recording != null ? "Recording TRACE telemetry" : "TRACE Connect")
                .setContentText(captureBusy ? captureStatus : linkStatus)
                .setContentIntent(openApp)
                .setOngoing(true)
                .setOnlyAlertOnce(true);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        }
        if (recording != null) {
            builder.addAction(action(1, STOP_RECORDING, "Stop recording"));
        }
        builder.addAction(action(2, DISCONNECT, "Disconnect"));
        return builder.build();
    }

    private Notification.Action action(int request, String intentAction, String label) {
        PendingIntent pending = PendingIntent.getService(this, request,
                new Intent(this, CaptureService.class).setAction(intentAction),
                PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Action.Builder(null, label, pending).build();
    }

    private void updateNotification() {
        boolean permissionGranted = Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU
                || checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                == PackageManager.PERMISSION_GRANTED;
        if (foreground && !destroyed && permissionGranted) {
            notifications.notify(NOTIFICATION_ID, notification());
        }
    }

    private void stopForegroundWhenIdle() {
        if (!linkActive && !captureBusy && recording == null) {
            if (foreground) {
                stopForeground(STOP_FOREGROUND_REMOVE);
                foreground = false;
            }
            stopSelf();
        }
    }

    @Override public synchronized void onDestroy() {
        destroyed = true;
        main.removeCallbacks(calibrationTimeout);
        main.removeCallbacks(gyroTimeout);
        ble.shutdown();
        stopRecording("Recording saved.");
        releaseWakeLock();
        disk.shutdown();
        super.onDestroy();
    }
}
