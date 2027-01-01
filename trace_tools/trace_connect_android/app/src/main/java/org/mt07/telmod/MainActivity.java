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
import android.content.res.ColorStateList;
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
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Comparator;
import java.util.EnumMap;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final int REQUEST_BLE = 1;
    private static final int REQUEST_ENABLE = 2;
    private static final int REQUEST_EXPORT = 3;
    private static final int REQUEST_NOTIFICATIONS = 4;
    private static final int REQUEST_REPLAY = 5;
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
    private final EnumMap<BleLink.Source, Button> tabs = new EnumMap<>(BleLink.Source.class);
    private Firmware updater;
    private BleLink.Source connectSource = BleLink.Source.LEAN;
    private int mapGeneration = -1;
    private String connectionError;
    private String exportStatus;
    private TextView linkStatus;
    private TextView imuValues;
    private TextView gpsValues;
    private TextView captureStatus;
    private TextView calibrationStatus;
    private TextView gyroCalibrationStatus;
    private TextView focCalibrationStatus;
    private TextView batteryVoltage;
    private Button connectionButton;
    private Switch canToggle;
    private TextView canStatus;
    private LinearLayout dashboard;
    private Button recordButton;
    private Button markerButton;
    private Button exportButton;
    private Button replayButton;
    private TextView batteryStatus;
    private Button batteryButton;
    private Button calibrationButton;
    private LinearLayout calibrationCard;
    private LinearLayout gyroCalibrationCard;
    private Button gyroCalibrationButton;
    private LinearLayout focCalibrationCard;
    private Button focCalibrationButton;
    private RideGauges gauges;
    private VehicleGauges vehicleGauges;
    private StreetDash streetDash;
    private LinearLayout streetCard;
    private LinearLayout vehicleCard;
    private RideMap map;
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
            main.postDelayed(this, 100);
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null) {
            connectSource = BleLink.Source.valueOf(
                    state.getString("connect_source", BleLink.Source.LEAN.name()));
            String pending = state.getString("exporting");
            if (pending != null) {
                exporting = new File(new File(getFilesDir(), "recordings"), pending);
            }
        } else {
            connectSource = BleLink.Source.valueOf(
                    getPreferences(MODE_PRIVATE).getString("source", BleLink.Source.LEAN.name()));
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
        content.addView(label("TRACE Connect", 29, PRIMARY, true));
        var sourceTabs = new LinearLayout(this);
        for (BleLink.Source source : BleLink.Source.values()) {
            Button tab = button(source.displayName, () -> selectSource(source));
            tab.setMinWidth(0);
            tab.setMaxLines(2);
            tab.setTextSize(13);
            tab.setPadding(dp(4), 0, dp(4), 0);
            var tabLayout = new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1);
            tabLayout.rightMargin = dp(4);
            sourceTabs.addView(tab, tabLayout);
            tabs.put(source, tab);
        }
        content.addView(sourceTabs);
        updateTabColors();

        LinearLayout connection = card(content, null);
        linkStatus = label("Disconnected", 17, ACCENT, true);
        connection.addView(linkStatus);
        connectionButton = button("Connect", () -> {
            if (service != null) {
                connectionError = null;
                CaptureService.State state = service.state();
                if (state.linkActive()) {
                    if (state.source() == connectSource) {
                        service.disconnect();
                    }
                } else {
                    requestConnection();
                }
            }
            render();
        });
        connection.addView(connectionButton);
        connection.addView(button("Core firmware", () -> {
            updater = service == null ? null : service.updater(this);
            if (updater == null) {
                android.widget.Toast.makeText(this, "Connect to Core and stop recording or calibration first.",
                        android.widget.Toast.LENGTH_LONG).show();
            } else updater.open();
        }));

        streetCard = card(content, null);
        streetDash = new StreetDash(this);
        streetCard.addView(streetDash, LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);

        dashboard = card(content, null);
        gauges = new RideGauges(this, true);
        dashboard.addView(gauges, LinearLayout.LayoutParams.MATCH_PARENT,
                dp(RideGauges.HEIGHT_DP + RideGauges.ENGINE_HEIGHT_DP));
        batteryVoltage = label("Battery — V", 17, PRIMARY, true);
        dashboard.addView(batteryVoltage);
        vehicleCard = card(content, "Motorcycle CAN");
        vehicleGauges = new VehicleGauges(this);
        vehicleCard.addView(vehicleGauges, LinearLayout.LayoutParams.MATCH_PARENT, dp(VehicleGauges.HEIGHT_DP));

        LinearLayout capture = card(content, "Recording");
        captureStatus = label("Connect to start recording.", 15, MUTED, false);
        capture.addView(captureStatus);
        canToggle = new Switch(this);
        canToggle.setText("Include CAN (GVRET CSV)");
        canToggle.setTextColor(PRIMARY);
        canToggle.setMinHeight(dp(48));
        canToggle.setChecked(getPreferences(MODE_PRIVATE).getBoolean("include_can", false));
        canToggle.setOnCheckedChangeListener((control, checked) ->
                getPreferences(MODE_PRIVATE).edit().putBoolean("include_can", checked).apply());
        capture.addView(canToggle);
        canStatus = label("", 13, MUTED, false);
        capture.addView(canStatus);
        recordButton = button("Start recording", () -> {
            if (service != null && service.state().source() == connectSource) {
                exportStatus = null;
                if (service.state().recording()) {
                    service.stopRecording("Recording saved.");
                } else {
                    service.startRecording(connectSource == BleLink.Source.BLETEST
                            && canToggle.isChecked());
                }
            }
            render();
        });
        markerButton = button("Mark event", () -> {
            if (service != null && service.markEvent()) {
                markerButton.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            }
        });
        exportButton = button("Export recording", this::chooseExport);
        replayButton = button("Replay recording", this::chooseReplay);
        capture.addView(recordButton);
        capture.addView(markerButton);
        capture.addView(exportButton);
        capture.addView(replayButton);

        LinearLayout navigation = card(content, "GPS map");
        gpsValues = label("Waiting for GPS data", 15, PRIMARY, false);
        navigation.addView(gpsValues);
        map = new RideMap(this);
        navigation.addView(map, LinearLayout.LayoutParams.MATCH_PARENT, dp(250));
        scroll.setOnScrollChangeListener((view, x, y, oldX, oldY) -> map.invalidate());
        LinearLayout mapControls = new LinearLayout(this);
        addMapControl(mapControls, "−", "Zoom out", () -> map.zoomBy(-1));
        addMapControl(mapControls, "+", "Zoom in", () -> map.zoomBy(1));
        addMapControl(mapControls, "Follow", "Follow GPS position", map::follow);
        navigation.addView(mapControls);
        Button mapTiles = button("Load OpenStreetMap", null);
        mapTiles.setOnClickListener(view -> mapTiles.setText(map.toggleTiles()
                ? "Hide OpenStreetMap tiles" : "Load OpenStreetMap"));
        navigation.addView(mapTiles);
        TextView attribution = label("© OpenStreetMap contributors", 12, MUTED, false);
        attribution.setOnClickListener(view -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW,
                        Uri.parse("https://www.openstreetmap.org/copyright")));
            } catch (ActivityNotFoundException ignored) {
                // Attribution remains visible without a browser.
            }
        });
        navigation.addView(attribution);

        calibrationCard = card(content, "Mount calibration");
        calibrationStatus = label("Hold the motorcycle upright and still.", 15, MUTED, false);
        calibrationCard.addView(calibrationStatus);
        calibrationButton = button("Calibrate mounting", this::confirmCalibration);
        calibrationCard.addView(calibrationButton);
        gyroCalibrationCard = card(content, "Gyroscope calibration");
        gyroCalibrationStatus = label("Park the motorcycle and switch off the engine.", 15, MUTED, false);
        gyroCalibrationCard.addView(gyroCalibrationStatus);
        gyroCalibrationButton = button("Calibrate gyro (CRT)", this::confirmGyroCalibration);
        gyroCalibrationCard.addView(gyroCalibrationButton);
        focCalibrationCard = card(content, "Fast offset compensation (FOC)");
        focCalibrationStatus = label("FOC status unavailable", 15, MUTED, false);
        focCalibrationCard.addView(focCalibrationStatus);
        focCalibrationButton = button("Calibrate accel and gyro (FOC)", this::confirmFocCalibration);
        focCalibrationCard.addView(focCalibrationButton);

        LinearLayout motion = card(content, "BMI270 motion");
        imuValues = label("Waiting for IMU data", 15, PRIMARY, false);
        imuValues.setTypeface(Typeface.MONOSPACE);
        motion.addView(imuValues);
        LinearLayout battery = card(content, "Screen-off capture");
        batteryStatus = label("", 15, MUTED, false);
        battery.addView(batteryStatus);
        batteryButton = button("Disable battery optimization", this::requestBatteryExemption);
        battery.addView(batteryButton);
        setContentView(scroll);
    }

    private void selectSource(BleLink.Source source) {
        if (connectSource == source) {
            return;
        }
        connectSource = source;
        getPreferences(MODE_PRIVATE).edit().putString("source", source.name()).apply();
        connectionError = null;
        exportStatus = null;
        map.clear();
        updateTabColors();
        render();
    }

    private void updateTabColors() {
        tabs.forEach((source, button) -> {
            boolean selected = connectSource == source;
            button.setSelected(selected);
            button.setBackgroundTintList(ColorStateList.valueOf(selected ? ACCENT : PANEL));
            button.setTextColor(selected ? BACKGROUND : PRIMARY);
        });
    }

    private void addMapControl(LinearLayout controls, String title, String description, Runnable action) {
        Button control = button(title, action);
        control.setContentDescription(description);
        controls.addView(control, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1));
    }

    private void confirmCalibration() {
        new AlertDialog.Builder(this).setTitle("Calibrate mounting")
                .setMessage("Stop and hold the motorcycle upright on level ground. Keep it still "
                        + "until the app reports the result.")
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Start", (dialog, button) -> {
                    if (service != null) {
                        service.requestCalibration();
                        render();
                    }
                }).show();
    }

    private void confirmGyroCalibration() {
        new AlertDialog.Builder(this).setTitle("Calibrate gyro (CRT)")
                .setMessage("Park the motorcycle, switch off the engine and keep the module still. "
                        + "The board will save CRT to ESP32 NVS. Perform FOC after CRT because a new CRT clears the previous FOC.")
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Start", (dialog, button) -> {
                    if (service != null) {
                        service.requestGyroCalibration();
                        render();
                    }
                }).show();
    }

    private void confirmFocCalibration() {
        new AlertDialog.Builder(this).setTitle("Calibrate accel and gyro (FOC)")
                .setMessage("Complete CRT first. With the engine off, place the module on a truly level surface with its sensor Z axis vertical. Verify level physically and keep the device completely stationary throughout. Both offsets will be saved to ESP32 NVS.")
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Start", (dialog, button) -> {
                    if (service != null) {
                        service.requestFocCalibration();
                        render();
                    }
                }).show();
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
        if (onClick != null) {
            button.setOnClickListener(view -> onClick.run());
        }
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
                        .putExtra(CaptureService.EXTRA_SOURCE, connectSource.name()));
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
        boolean local = state != null && state.source() == connectSource;
        String link = local ? state.linkStatus() : state != null && state.linkActive()
                ? "Connection active in " + state.source().displayName : "Disconnected";
        linkStatus.setText(connectionError == null ? link : connectionError);
        String capture = local ? state.captureStatus() : "Connect to start recording.";
        captureStatus.setText(exportStatus == null ? capture : exportStatus);
        renderSamples(local ? state : null);
        updateButtons(state);
    }

    private void renderSamples(CaptureService.State state) {
        long now = SystemClock.elapsedRealtime();
        Telemetry.Imu imu = state == null ? null : state.imu();
        Telemetry.Position position = state == null ? null : state.position();
        Telemetry.Gps gps = state == null ? null : state.gps();
        boolean positionFresh = position != null && now - state.positionReceived() <= 2_000;
        Telemetry.Lean lean = state == null || now - state.leanReceived() > 2_000
                ? null : state.lean();
        Telemetry.Engine engine = state == null || !state.linkReady()
                || now - state.engineReceived() >= 1_000 ? null : state.engine();
        gauges.show(positionFresh ? position : null, lean, engine);
        Telemetry.Vehicle vehicle = state == null || !state.linkReady() || now - state.vehicleReceived() > 1000
                ? null : state.vehicle();
        vehicleGauges.show(vehicle, engine);
        streetDash.show(positionFresh ? position : null, engine, vehicle, vehicleGauges.decelReading());
        Telemetry.Battery battery = state == null || !state.linkReady()
                || now - state.batteryReceived() >= 2_000 ? null : state.battery();
        batteryVoltage.setText(battery == null ? "Battery — V"
                : String.format(Locale.ROOT, "Battery %.1f V", battery.millivolts() / 1000.0));
        if (state != null && state.linkGeneration() != mapGeneration) {
            mapGeneration = state.linkGeneration();
            map.clear();
        }
        map.show(positionFresh ? position : null);
        if (imu == null) {
            imuValues.setText("Waiting for IMU data");
        } else if (now - state.imuReceived() > 2_000) {
            imuValues.setText("IMU stream paused");
        } else {
            double g = 8.0 / 32768.0;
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

    private void chooseReplay() {
        File[] recordings = Arrays.stream(contextCaptures())
                .filter(file -> file.getName().endsWith(".mlog"))
                .toArray(File[]::new);
        if (recordings.length == 0) {
            pickReplayFile();
            return;
        }
        String[] choices = new String[recordings.length + 1];
        for (int i = 0; i < recordings.length; i++) {
            choices[i] = recordings[i].getName();
        }
        choices[recordings.length] = "Open MotoLog file…";
        new AlertDialog.Builder(this).setTitle("Replay a recording")
                .setItems(choices, (dialog, index) -> {
                    if (index == recordings.length) {
                        pickReplayFile();
                    } else {
                        startActivity(new Intent(this, ReplayActivity.class).putExtra(
                                ReplayActivity.EXTRA_SAVED_FILE, recordings[index].getName()));
                    }
                })
                .setNegativeButton("Cancel", null).show();
    }

    private void pickReplayFile() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*");
        try {
            startActivityForResult(pick, REQUEST_REPLAY);
        } catch (ActivityNotFoundException error) {
            exportStatus = "Android’s file picker is unavailable.";
            render();
        }
    }

    private void chooseExport() {
        CaptureService.State state = service == null ? null : service.state();
        if (state == null || state.recording() || state.captureBusy() || exportBusy || exporting != null) {
            return;
        }
        File[] captures = contextCaptures();
        if (captures.length == 0) {
            exportStatus = "No saved recordings found.";
            render();
            return;
        }
        if (captures.length == 1) {
            pickExport(captures[0]);
        } else {
            String[] names = Arrays.stream(captures).map(File::getName).toArray(String[]::new);
            new AlertDialog.Builder(this).setTitle("Export a recording")
                    .setItems(names, (dialog, index) -> pickExport(captures[index]))
                    .setNegativeButton("Cancel", null).show();
        }
    }

    private File[] contextCaptures() {
        File[] captures = CaptureService.savedCaptures(this);
        if (captures == null) {
            return new File[0];
        }
        return Arrays.stream(captures).filter(file -> {
            String name = file.getName();
            if (name.endsWith(CanCaptureFile.SUFFIX) || name.startsWith("trace-bletest-")) {
                return connectSource == BleLink.Source.BLETEST;
            }
            if (name.startsWith("trace-simulator-")) {
                return connectSource == BleLink.Source.SIMULATOR;
            }
            return connectSource == BleLink.Source.LEAN;
        }).sorted(Comparator.comparing(File::getName).reversed()).toArray(File[]::new);
    }

    private void pickExport(File source) {
        exporting = source;
        render();
        Intent pick = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType(source.getName().endsWith(".mlog") ? "application/octet-stream" : "text/csv")
                .putExtra(Intent.EXTRA_TITLE, exporting.getName());
        startActivityForResult(pick, REQUEST_EXPORT);
    }

    private void export(Uri destination, File source) {
        exportBusy = true;
        exportStatus = "Exporting recording…";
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
                    exportStatus = done ? "Recording exported."
                            : "Export failed. The recording is still saved in the app.";
                    render();
                }
            });
        });
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == Firmware.PICK && resultCode == RESULT_OK && updater != null &&
                data != null && data.getData() != null) {
            updater.load(data.getData(), "local");
            return;
        }
        if (requestCode == REQUEST_ENABLE && resultCode == RESULT_OK) {
            requestConnection();
        } else if (requestCode == REQUEST_REPLAY && resultCode == RESULT_OK
                && data != null && data.getData() != null) {
            startActivity(new Intent(this, ReplayActivity.class).setData(data.getData())
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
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
        boolean local = state != null && state.source() == connectSource;
        boolean anyRecording = state != null && state.recording();
        boolean recording = local && anyRecording;
        boolean waiting = state == null || state.captureBusy();
        connectionButton.setText(linkActive && local ? "Disconnect" : "Connect");
        connectionButton.setEnabled(linkActive ? local : !waiting);
        boolean leanSource = connectSource == BleLink.Source.LEAN;
        boolean canContext = connectSource == BleLink.Source.BLETEST;
        boolean simulator = connectSource == BleLink.Source.SIMULATOR;
        recordButton.setText(recording ? "Stop recording"
                : simulator ? "Record telemetry CSV" : "Record MotoLog (.mlog)");
        streetCard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        dashboard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        vehicleCard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        calibrationCard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        gyroCalibrationCard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        focCalibrationCard.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        calibrationButton.setEnabled(local && state.canCalibrate());
        gyroCalibrationButton.setEnabled(local && state.canCalibrateGyro());
        focCalibrationButton.setEnabled(local && state.canCalibrateFoc());
        if (local) {
            calibrationStatus.setText(state.calibrationStatus());
            gyroCalibrationStatus.setText(state.gyroCalibrationStatus());
            focCalibrationStatus.setText(state.focCalibrationStatus());
        } else {
            gyroCalibrationStatus.setText("Park the motorcycle and switch off the engine.");
            focCalibrationStatus.setText("FOC status unavailable");
        }
        canToggle.setVisibility(canContext ? View.VISIBLE : View.GONE);
        canToggle.setEnabled(!waiting && !anyRecording);
        String canDetail = canContext && local ? state.canStatus() : "";
        if (canContext && local && state.linkReady() && !state.canCaptureCan()) {
            canDetail = "CAN requires CAN-enabled bletest firmware and a compatible BLE connection.";
        }
        canStatus.setText(canDetail);
        canStatus.setVisibility(canDetail.isEmpty() ? View.GONE : View.VISIBLE);
        boolean canStart = !waiting && !exportBusy && exporting == null;
        recordButton.setEnabled(recording || (local && canStart && state.canRecord()));
        markerButton.setEnabled(recording);
        exportButton.setEnabled(!anyRecording && canStart && state.savedCaptures());
        replayButton.setVisibility(simulator ? View.GONE : View.VISIBLE);
        replayButton.setEnabled(!anyRecording && canStart);
    }

    @Override protected void onStart() {
        super.onStart();
        map.setActive(true);
        bound = bindService(new Intent(this, CaptureService.class), connection, BIND_AUTO_CREATE);
        main.post(renderTick);
    }

    @Override protected void onResume() {
        super.onResume();
        renderBatteryStatus();
    }

    @Override protected void onStop() {
        map.setActive(false);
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
        state.putString("connect_source", connectSource.name());
        if (exporting != null) {
            state.putString("exporting", exporting.getName());
        }
    }

    @Override protected void onDestroy() {
        if (updater != null) updater.cancel();
        destroyed = true;
        map.close();
        disk.shutdown();
        super.onDestroy();
    }
}
