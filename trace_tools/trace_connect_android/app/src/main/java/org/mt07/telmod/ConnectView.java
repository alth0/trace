package org.mt07.telmod;

import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.SystemClock;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import java.util.EnumMap;
import java.util.Locale;

/** Screen layout and display formatting. The service owns the active connection. */
final class ConnectView {
    private final MainActivity host;
    private int mapGeneration = -1;
    private final EnumMap<BleLink.Source, Button> tabs = new EnumMap<>(BleLink.Source.class);
    Button importButton;
    static final int BACKGROUND = Color.rgb(16, 20, 25);
    static final int PANEL = Color.rgb(22, 31, 37);
    static final int PRIMARY = Color.rgb(235, 243, 249);
    static final int MUTED = Color.rgb(168, 188, 205);
    static final int ACCENT = Color.rgb(103, 226, 190);

    TextView linkStatus;
    TextView imuValues;
    TextView gpsValues;
    TextView captureStatus;
    TextView calibrationStatus;
    TextView gyroCalibrationStatus;
    TextView focCalibrationStatus;
    TextView batteryVoltage;
    Button connectionButton;
    Switch canToggle;
    TextView canStatus;
    LinearLayout dashboard;
    Button recordButton;
    Button markerButton;
    Button replayButton;
    TextView batteryStatus;
    Button batteryButton;
    Button calibrationButton;
    LinearLayout calibrationCard;
    LinearLayout gyroCalibrationCard;
    Button gyroCalibrationButton;
    LinearLayout focCalibrationCard;
    Button focCalibrationButton;
    RideGauges gauges;
    VehicleGauges vehicleGauges;
    Button firmwareButton;
    Button advancedButton;
    LinearLayout advanced;
    TextView health, rates, stats, deviceSupply;
    final LinearLayout[] pages = new LinearLayout[4];
    final Button[] navigation = new Button[4];
    ScrollView scroll;
    int page;
    RecordingLibrary library;
    boolean libraryBlocked;
    LinearLayout vehicleCard;
    RideMap map;

    ConnectView(MainActivity host, java.util.concurrent.ExecutorService disk, int initialPage) {
        this.host = host;
        var root = column();
        root.setBackgroundColor(BACKGROUND);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        var header = new LinearLayout(host);
        header.setGravity(android.view.Gravity.CENTER_VERTICAL);
        header.setPadding(dp(16), 0, dp(12), 0);
        linkStatus = label("Disconnected", 13, MUTED, false);
        linkStatus.setMaxLines(2);
        var identity = column();
        identity.addView(label("TRACE  /  Connect", 20, PRIMARY, true));
        identity.addView(linkStatus);
        header.addView(identity, new LinearLayout.LayoutParams(0, -2, 1));
        connectionButton = button("Connect", host::toggleConnection);
        header.addView(connectionButton);
        root.addView(header);
        scroll = new ScrollView(host);
        var content = column();
        content.setPadding(dp(14), 0, dp(14), dp(12));
        scroll.addView(content);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        for (int i = 0; i < pages.length; i++) {
            pages[i] = column();
            content.addView(pages[i]);
        }
        var live = pages[0];
        var rides = pages[1];
        var device = pages[2];
        var diagnostic = pages[3];
        var sources = card(diagnostic, "Bluetooth source");
        var sourceTabs = new LinearLayout(host);
        for (BleLink.Source source : BleLink.Source.values()) {
            Button tab = button(source.displayName, () -> host.selectSource(source));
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
        sources.addView(sourceTabs);

        rates = label("", 13, MUTED, false);
        sources.addView(rates);
        var maintenance = card(device, "TRACE Core");
        deviceSupply = label("", 15, PRIMARY, false);
        maintenance.addView(deviceSupply);
        firmwareButton = button("Firmware and updates", host::openFirmware);
        maintenance.addView(firmwareButton);

        var instruments = column();
        live.addView(instruments);
        dashboard = card(instruments, null);
        gauges = new RideGauges(host);
        dashboard.addView(gauges, LinearLayout.LayoutParams.MATCH_PARENT,
                dp(RideGauges.HEIGHT_DP));
        batteryVoltage = label("Battery — V", 17, PRIMARY, true);
        stats = label("", 13, MUTED, false);
        dashboard.addView(stats);
        health = label("", 13, MUTED, true);
        instruments.addView(health);
        instruments.addView(batteryVoltage);
        vehicleCard = card(diagnostic, "Motorcycle CAN");
        vehicleGauges = new VehicleGauges(host);
        vehicleCard.addView(vehicleGauges, LinearLayout.LayoutParams.MATCH_PARENT, dp(VehicleGauges.HEIGHT_DP));

        LinearLayout capture = column();
        capture.setPadding(dp(12), 0, dp(12), 0);
        root.addView(capture);
        captureStatus = label("Connect to start recording.", 15, MUTED, false);
        captureStatus.setMaxLines(2);
        capture.addView(captureStatus);
        canToggle = new Switch(host);
        canToggle.setText("Include CAN (GVRET CSV)");
        canToggle.setTextColor(PRIMARY);
        canToggle.setMinHeight(dp(48));
        canToggle.setChecked(host.getPreferences(android.content.Context.MODE_PRIVATE).getBoolean("include_can", false));
        canToggle.setOnCheckedChangeListener((control, checked) ->
                host.getPreferences(android.content.Context.MODE_PRIVATE).edit().putBoolean("include_can", checked).apply());
        sources.addView(canToggle);
        canStatus = label("", 13, MUTED, false);
        sources.addView(canStatus);
        recordButton = button("Start recording", host::toggleRecording);
        markerButton = button("Mark event", host::mark);
        var tools = new LinearLayout(host);
        tools.addView(markerButton, new LinearLayout.LayoutParams(0, -2, 1));
        tools.addView(recordButton, new LinearLayout.LayoutParams(0, -2, 1));
        capture.addView(tools);
        var imports = new LinearLayout(host);
        replayButton = button("Open file", () -> host.pickReplayFile(MainActivity.REQUEST_REPLAY));
        imports.addView(replayButton, new LinearLayout.LayoutParams(0, -2, 1));
        importButton = button("Import", () -> host.pickReplayFile(MainActivity.REQUEST_IMPORT));
        imports.addView(importButton, new LinearLayout.LayoutParams(0, -2, 1));
        rides.addView(imports);
        var list = column();
        rides.addView(list);
        library = new RecordingLibrary(host, list, disk, host::pickExport);

        LinearLayout navigation = card(live, "Route");
        gpsValues = label("Waiting for GNSS data", 15, PRIMARY, false);
        card(diagnostic, "GNSS").addView(gpsValues);
        map = new RideMap(host);
        navigation.addView(map, LinearLayout.LayoutParams.MATCH_PARENT, dp(250));
        scroll.setOnScrollChangeListener((view, x, y, oldX, oldY) -> map.invalidate());
        LinearLayout mapControls = new LinearLayout(host);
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
                host.startActivity(new Intent(Intent.ACTION_VIEW,
                        Uri.parse("https://www.openstreetmap.org/copyright")));
            } catch (ActivityNotFoundException ignored) {
                // Attribution remains visible without a browser.
            }
        });
        navigation.addView(attribution);

        calibrationCard = card(device, "Mount calibration");
        calibrationStatus = label("Hold the motorcycle upright and still.", 15, MUTED, false);
        calibrationCard.addView(calibrationStatus);
        calibrationButton = button("Calibrate mounting", host::confirmCalibration);
        calibrationCard.addView(calibrationButton);
        advanced = column();
        advanced.setVisibility(View.GONE);
        advancedButton = button("Advanced sensor calibration", () -> advanced.setVisibility(
                advanced.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE));
        device.addView(advancedButton);
        device.addView(advanced);
        gyroCalibrationCard = card(advanced, "Gyroscope calibration");
        gyroCalibrationStatus = label("Park the motorcycle and switch off the engine.", 15, MUTED, false);
        gyroCalibrationCard.addView(gyroCalibrationStatus);
        gyroCalibrationButton = button("Calibrate gyro (CRT)", host::confirmGyroCalibration);
        gyroCalibrationCard.addView(gyroCalibrationButton);
        focCalibrationCard = card(advanced, "Fast offset compensation (FOC)");
        focCalibrationStatus = label("FOC status unavailable", 15, MUTED, false);
        focCalibrationCard.addView(focCalibrationStatus);
        focCalibrationButton = button("Calibrate accel and gyro (FOC)", host::confirmFocCalibration);
        focCalibrationCard.addView(focCalibrationButton);

        LinearLayout motion = card(diagnostic, "BMI270 motion");
        imuValues = label("Waiting for IMU data", 15, PRIMARY, false);
        imuValues.setTypeface(Typeface.MONOSPACE);
        motion.addView(imuValues);
        LinearLayout battery = card(device, "Screen-off capture");
        batteryStatus = label("", 15, MUTED, false);
        battery.addView(batteryStatus);
        batteryButton = button("Disable battery optimization", host::requestBatteryExemption);
        battery.addView(batteryButton);
        var bar = new LinearLayout(host);
        String[] names = {"Live", "Rides", "Device", "Diagnostics"};
        for (int i = 0; i < names.length; i++) {
            int destination = i;
            Button tab = button(names[i], () -> navigate(destination));
            tab.setMinWidth(0);
            tab.setPadding(0, 0, 0, 0);
            tab.setTextSize(13);
            this.navigation[i] = tab;
            bar.addView(tab, new LinearLayout.LayoutParams(0, -2, i == 3 ? 1.4f : 1));
        }
        root.addView(bar);
        // Keep the map next to the instruments on landscape phones and tablets.
        live.addOnLayoutChangeListener((view, left, top, right, bottom, oldL, oldT, oldR, oldB) -> {
            boolean wide = right - left >= dp(640);
            if (wide == (live.getOrientation() == LinearLayout.HORIZONTAL)) return;
            live.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
            instruments.setLayoutParams(new LinearLayout.LayoutParams(wide ? 0 : -1, -2, wide ? 1 : 0));
            var params = new LinearLayout.LayoutParams(wide ? 0 : -1, -2, wide ? 1 : 0);
            params.setMargins(wide ? dp(12) : 0, dp(12), 0, 0);
            navigation.setLayoutParams(params);
        });
        host.setContentView(root);
        navigate(initialPage);
    }

    private void navigate(int destination) {
        page = destination;
        for (int i = 0; i < pages.length; i++) {
            pages[i].setVisibility(i == page ? View.VISIBLE : View.GONE);
            navigation[i].setTextColor(i == page ? ACCENT : MUTED);
            navigation[i].setBackgroundTintList(ColorStateList.valueOf(i == page ? PANEL : BACKGROUND));
        }
        scroll.scrollTo(0, 0);
        map.setActive(page == 0);
        if (page == 1) library.refresh(libraryBlocked);
    }

    void updateTabColors(BleLink.Source connectSource) {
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

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(host);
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
        TextView view = new TextView(host);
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
        Button button = new Button(host);
        button.setText(text);
        button.setAllCaps(false);
        button.setTextColor(new ColorStateList(new int[][]{{android.R.attr.state_enabled}, {}},
                new int[]{PRIMARY, 0xff82909b}));
        button.setBackgroundTintList(ColorStateList.valueOf(0xff26363e));
        button.setMinHeight(dp(48));
        if (onClick != null) {
            button.setOnClickListener(view -> onClick.run());
        }
        return button;
    }

    private int dp(int value) {
        return Math.round(value * host.getResources().getDisplayMetrics().density);
    }

    void updateButtons(CaptureService.State state, BleLink.Source connectSource, boolean exporting) {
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
        tabs.values().forEach(tab -> tab.setEnabled(!linkActive && !waiting && !anyRecording));
        recordButton.setText(recording ? "Stop recording" : simulator ? "Record CSV" : "Start recording");
        recordButton.setBackgroundTintList(ColorStateList.valueOf(recording ? 0xff963749 : 0xff17675e));
        advancedButton.setVisibility(leanSource ? View.VISIBLE : View.GONE);
        firmwareButton.setEnabled(local && state.canUpdate());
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
        boolean canStart = !waiting && !exporting;
        recordButton.setEnabled(recording || (local && canStart && state.canRecord()));
        markerButton.setEnabled(recording);
        replayButton.setEnabled(!anyRecording && canStart);
        importButton.setEnabled(!anyRecording && canStart);
        boolean blocked = anyRecording || !canStart;
        if (blocked != libraryBlocked) {
            libraryBlocked = blocked;
            if (page == 1) library.refresh(blocked);
        }
    }

    void renderSamples(CaptureService.State state) {
        long now = SystemClock.elapsedRealtime();
        Telemetry.Imu imu = state == null ? null : state.imu();
        Telemetry.Position position = state == null ? null : state.position();
        Telemetry.Gps gps = state == null ? null : state.gps();
        boolean positionFresh = position != null && now - state.positionReceived() <= 2_000;
        Telemetry.Engine engine = state == null || !state.linkReady()
                || now - state.engineReceived() > 1_000 ? null : state.engine();
        Telemetry.Vehicle vehicle = state == null || !state.linkReady() || now - state.vehicleReceived() > 1000
                ? null : state.vehicle();
        vehicleGauges.show(vehicle, engine);
        Telemetry.Battery battery = state == null || !state.linkReady()
                || now - state.batteryReceived() >= 2_000 ? null : state.battery();
        batteryVoltage.setText(battery == null || !battery.valid() ? "Battery — V"
                : String.format(Locale.ROOT, "Battery %.1f V", battery.millivolts() / 1000.0));
        deviceSupply.setText(batteryVoltage.getText());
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

}
