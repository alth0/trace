package org.mt07.telmod;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Comparator;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final int REQUEST_BLE = 1;
    private static final int REQUEST_ENABLE = 2;
    private static final int REQUEST_EXPORT = 3;
    private static final int REQUEST_NOTIFICATIONS = 4;
    private static final int BACKGROUND = Color.rgb(15, 23, 33);
    private static final int PANEL = Color.rgb(28, 41, 54);
    private static final int PRIMARY = Color.rgb(235, 243, 249);
    private static final int MUTED = Color.rgb(168, 188, 205);
    private static final int ACCENT = Color.rgb(103, 226, 190);

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService disk = Executors.newSingleThreadExecutor();
    private CaptureService service;
    private boolean bound;
    private boolean exportBusy;
    private boolean destroyed;
    private boolean connectSimulator;
    private String connectionError;
    private String exportStatus;
    private TextView linkStatus;
    private TextView imuValues;
    private TextView gpsValues;
    private TextView captureStatus;
    private Button connectionButton;
    private Button simulatorButton;
    private Button recordButton;
    private Button markerButton;
    private Button exportButton;
    private TextView batteryStatus;
    private Button batteryButton;
    private File exporting;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            service = ((CaptureService.LocalBinder) binder).service();
            render();
        }

        @Override public void onServiceDisconnected(ComponentName name) {
            service = null;
            render();
        }
    };

    private final Runnable renderTick = new Runnable() {
        @Override public void run() {
            render();
            main.postDelayed(this, 200);
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null) {
            connectSimulator = state.getBoolean("connect_simulator");
            String pending = state.getString("exporting");
            if (pending != null) {
                exporting = new File(new File(getFilesDir(), "recordings"), pending);
            }
        }
        buildScreen();
        render();
    }

    private void buildScreen() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(BACKGROUND);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        LinearLayout content = column();
        content.setPadding(dp(20), dp(18), dp(20), dp(24));
        scroll.addView(content);
        content.addView(label("MT07 Telemetry", 29, PRIMARY, true));

        LinearLayout connection = card(content, null);
        linkStatus = label("Disconnected", 17, ACCENT, true);
        connection.addView(linkStatus);
        connectionButton = button("Connect to bletest", () -> {
            if (service != null) {
                connectionError = null;
                if (service.state().linkActive()) {
                    service.disconnect();
                } else {
                    connectSimulator = false;
                    requestConnection();
                }
            }
            render();
        });
        connection.addView(connectionButton);
        simulatorButton = button("Connect to simulator", () -> {
            connectionError = null;
            connectSimulator = true;
            requestConnection();
        });
        connection.addView(simulatorButton);

        LinearLayout motion = card(content, "BMI270 motion");
        imuValues = label("Waiting for IMU data", 15, PRIMARY, false);
        imuValues.setTypeface(Typeface.MONOSPACE);
        motion.addView(imuValues);

        LinearLayout navigation = card(content, "GPS");
        gpsValues = label("Waiting for GPS data", 15, PRIMARY, false);
        navigation.addView(gpsValues);

        LinearLayout capture = card(content, "Recording");
        captureStatus = label("Ready when the replay stream is connected.", 15, MUTED, false);
        capture.addView(captureStatus);
        recordButton = button("Start recording", () -> {
            if (service != null) {
                exportStatus = null;
                if (service.state().recording()) {
                    service.stopRecording("Recording saved.");
                } else {
                    service.startRecording();
                }
            }
            render();
        });
        markerButton = button("Mark event", () -> {
            if (service != null && service.markEvent()) {
                markerButton.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            }
        });
        exportButton = button("Export CSV", this::chooseExport);
        capture.addView(recordButton);
        capture.addView(markerButton);
        capture.addView(exportButton);
        LinearLayout battery = card(content, "Screen-off capture");
        batteryStatus = label("", 15, MUTED, false);
        battery.addView(batteryStatus);
        batteryButton = button("Disable battery optimization", this::requestBatteryExemption);
        battery.addView(batteryButton);
        setContentView(scroll);
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    private LinearLayout card(LinearLayout parent, String title) {
        LinearLayout container = column();
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(PANEL);
        shape.setCornerRadius(dp(14));
        container.setBackground(shape);
        container.setPadding(dp(16), dp(14), dp(16), dp(12));
        var layout = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        layout.topMargin = dp(12);
        parent.addView(container, layout);
        if (title != null) {
            container.addView(label(title, 18, ACCENT, true));
        }
        return container;
    }

    private TextView label(String text, int size, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setPadding(0, dp(3), 0, dp(5));
        if (bold) {
            view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        }
        return view;
    }

    private Button button(String text, Runnable onClick) {
        Button button = new Button(this);
        button.setText(text);
        button.setAllCaps(false);
        button.setMinHeight(dp(48));
        button.setOnClickListener(view -> onClick.run());
        return button;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    @SuppressLint("MissingPermission")
    private void requestConnection() {
        String[] permissions = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                ? new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}
                : new String[]{Manifest.permission.ACCESS_FINE_LOCATION};
        for (String permission : permissions) {
            if (checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(permissions, REQUEST_BLE);
                return;
            }
        }
        BluetoothManager manager = getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
        if (adapter == null) {
            connectionError = "Bluetooth LE is unavailable on this phone.";
        } else if (!adapter.isEnabled()) {
            startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQUEST_ENABLE);
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED
                && !getPreferences(MODE_PRIVATE).getBoolean("asked_notifications", false)) {
            getPreferences(MODE_PRIVATE).edit().putBoolean("asked_notifications", true).apply();
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQUEST_NOTIFICATIONS);
        } else {
            try {
                startForegroundService(new Intent(this, CaptureService.class)
                        .setAction(CaptureService.CONNECT)
                        .putExtra(CaptureService.EXTRA_SIMULATOR, connectSimulator));
            } catch (IllegalStateException | SecurityException error) {
                connectionError = "Could not start background capture. Open the app and try again.";
            }
        }
        render();
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions,
                                                     int[] results) {
        super.onRequestPermissionsResult(requestCode, permissions, results);
        if (requestCode == REQUEST_BLE) {
            if (results.length == 0) {
                return;
            }
            for (int result : results) {
                if (result != PackageManager.PERMISSION_GRANTED) {
                    connectionError = "Bluetooth scan permission was declined.";
                    render();
                    return;
                }
            }
            requestConnection();
        } else if (requestCode == REQUEST_NOTIFICATIONS) {
            // Foreground capture also works when notification permission is declined.
            requestConnection();
        }
    }

    private boolean batteryExempt() {
        return getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(getPackageName());
    }

    private void requestBatteryExemption() {
        if (batteryExempt()) {
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                    Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException | SecurityException error) {
            try {
                startActivity(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS));
            } catch (ActivityNotFoundException unavailable) {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
        }
    }

    private void renderBatteryStatus() {
        boolean exempt = batteryExempt();
        batteryStatus.setText(exempt ? "Battery optimization is disabled for this app."
                : "Allow the app to keep recording when Android enters idle mode.");
        batteryButton.setEnabled(!exempt);
    }

    private void render() {
        CaptureService.State state = service == null ? null : service.state();
        String link = state == null ? "Disconnected" : state.linkStatus();
        linkStatus.setText(connectionError == null ? link : connectionError);
        String capture = state == null ? "Ready when the replay stream is connected." : state.captureStatus();
        captureStatus.setText(exportStatus == null ? capture : exportStatus);
        renderSamples(state);
        updateButtons(state);
    }

    private void renderSamples(CaptureService.State state) {
        long now = SystemClock.elapsedRealtime();
        Telemetry.Imu imu = state == null ? null : state.imu();
        Telemetry.Position position = state == null ? null : state.position();
        Telemetry.Gps gps = state == null ? null : state.gps();
        if (imu == null) {
            imuValues.setText("Waiting for IMU data");
        } else if (now - state.imuReceived() > 2_000) {
            imuValues.setText("IMU stream paused");
        } else {
            double g = 4.0 / 32768.0;
            double dps = 1000.0 / 32768.0;
            imuValues.setText(String.format(Locale.ROOT,
                    "Accel (g) · X / Y / Z%n%+.3f  %+.3f  %+.3f%n%n"
                    + "Gyro (°/s) · X / Y / Z%n%+.1f  %+.1f  %+.1f",
                    imu.ax() * g, imu.ay() * g, imu.az() * g,
                    imu.gx() * dps, imu.gy() * dps, imu.gz() * dps));
        }
        if (position == null) {
            gpsValues.setText("Waiting for GPS data");
        } else if (now - state.positionReceived() > 2_000) {
            gpsValues.setText("GPS stream paused");
        } else {
            String fix = String.format(Locale.ROOT, "Fix %d · %d satellites",
                    position.fix(), position.satellites());
            String report = position.valid()
                    ? String.format(Locale.ROOT, "%s%n%.1f km/h · %.1f m MSL%n%.6f°, %.6f°", fix,
                            position.speed() * 0.036, position.altitude() / 1000.0,
                            position.latitude() * 1.0e-7, position.longitude() * 1.0e-7)
                    : fix + "\nWaiting for a valid position";
            if (gps != null && gps.valid() && now - state.gpsReceived() <= 2_000) {
                report += String.format(Locale.ROOT, "%nNorth %+.2f / East %+.2f m/s%nSpeed accuracy %.2f m/s",
                        gps.north() / 1000.0, gps.east() / 1000.0, gps.accuracy() / 1000.0);
            }
            gpsValues.setText(report);
        }
    }

    private void chooseExport() {
        CaptureService.State state = service == null ? null : service.state();
        if (state == null || state.recording() || state.captureBusy() || exportBusy || exporting != null) {
            return;
        }
        File[] captures = CaptureService.savedCaptures(this);
        if (captures == null || captures.length == 0) {
            exportStatus = "No saved recordings found.";
            render();
            return;
        }
        Arrays.sort(captures, Comparator.comparing(File::getName).reversed());
        if (captures.length == 1) {
            pickExport(captures[0]);
        } else {
            String[] names = Arrays.stream(captures).map(File::getName).toArray(String[]::new);
            new AlertDialog.Builder(this).setTitle("Export a recording")
                    .setItems(names, (dialog, index) -> pickExport(captures[index]))
                    .setNegativeButton("Cancel", null).show();
        }
    }

    private void pickExport(File source) {
        exporting = source;
        render();
        Intent pick = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("text/csv")
                .putExtra(Intent.EXTRA_TITLE, exporting.getName());
        startActivityForResult(pick, REQUEST_EXPORT);
    }

    private void export(Uri destination, File source) {
        exportBusy = true;
        exportStatus = "Exporting CSV…";
        render();
        disk.execute(() -> {
            boolean copied = false;
            try (OutputStream stream = getContentResolver().openOutputStream(destination, "w")) {
                if (stream != null) {
                    Files.copy(source.toPath(), stream);
                    copied = true;
                }
            } catch (IOException | SecurityException error) {
                copied = false;
            }
            boolean done = copied;
            main.post(() -> {
                exportBusy = false;
                if (!destroyed) {
                    exportStatus = done ? "CSV exported."
                            : "CSV export failed. The recording is still saved in the app.";
                    render();
                }
            });
        });
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_ENABLE && resultCode == RESULT_OK) {
            requestConnection();
        } else if (requestCode == REQUEST_EXPORT) {
            File source = exporting;
            exporting = null;
            if (resultCode == RESULT_OK && data != null && data.getData() != null && source != null) {
                export(data.getData(), source);
            } else {
                render();
            }
        }
    }

    private void updateButtons(CaptureService.State state) {
        boolean linkActive = state != null && state.linkActive();
        boolean recording = state != null && state.recording();
        boolean waiting = state == null || state.captureBusy();
        connectionButton.setText(linkActive ? "Disconnect" : "Connect to bletest");
        connectionButton.setEnabled(linkActive || !waiting);
        simulatorButton.setVisibility(linkActive ? View.GONE : View.VISIBLE);
        simulatorButton.setEnabled(!waiting);
        recordButton.setText(recording ? "Stop recording" : "Start recording");
        boolean canStart = !waiting && !exportBusy && exporting == null;
        recordButton.setEnabled(recording || (canStart && state.canRecord()));
        markerButton.setEnabled(recording);
        exportButton.setEnabled(!recording && canStart && state.savedCaptures());
    }

    @Override protected void onStart() {
        super.onStart();
        bound = bindService(new Intent(this, CaptureService.class), connection, BIND_AUTO_CREATE);
        main.post(renderTick);
    }

    @Override protected void onResume() {
        super.onResume();
        renderBatteryStatus();
    }

    @Override protected void onStop() {
        main.removeCallbacks(renderTick);
        if (bound) {
            unbindService(connection);
            bound = false;
        }
        service = null;
        super.onStop();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putBoolean("connect_simulator", connectSimulator);
        if (exporting != null) {
            state.putString("exporting", exporting.getName());
        }
    }

    @Override protected void onDestroy() {
        destroyed = true;
        disk.shutdown();
        super.onDestroy();
    }
}
