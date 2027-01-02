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

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final int REQUEST_BLE = 1;
    private static final int REQUEST_ENABLE = 2;
    private static final int REQUEST_EXPORT = 3;
    private static final int REQUEST_NOTIFICATIONS = 4;
    static final int REQUEST_REPLAY = 5;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService disk = Executors.newSingleThreadExecutor();
    private CaptureService service;
    private boolean bound;
    private boolean exportBusy;
    private boolean destroyed;
    private Firmware updater;
    private BleLink.Source connectSource = BleLink.Source.LEAN;
    private String connectionError;
    private String exportStatus;
    private ConnectView ui;
    private long nextDetails;
    static final int REQUEST_IMPORT = 6;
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
            if (SystemClock.elapsedRealtime() >= nextDetails) {
                nextDetails = SystemClock.elapsedRealtime() + 200;
                render();
            } else if (ui.page == 0 && service != null) {
                var f = service.frame();
                ui.gauges.show(f.position(), f.lean(), f.engine(), f.vehicle());
            }
            main.postDelayed(this, 40);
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
        }
        ui = new ConnectView(this, disk, state == null ? 0 : state.getInt("page", 0));
        ui.updateTabColors(connectSource);
        render();
    }

    void toggleConnection() {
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
    }

    void openFirmware() {
        updater = service == null ? null : service.updater(this);
        if (updater == null) {
            android.widget.Toast.makeText(this, "Connect to Core and stop recording or calibration first.",
                    android.widget.Toast.LENGTH_LONG).show();
        } else updater.open();
    }

    void toggleRecording() {
        if (service != null && service.state().source() == connectSource) {
            exportStatus = null;
            if (service.state().recording()) {
                service.stopRecording("Recording saved.");
            } else {
                service.startRecording(connectSource == BleLink.Source.BLETEST
                        && ui.canToggle.isChecked());
            }
        }
        render();
    }

    void mark() {
        if (service != null && service.markEvent()) {
            ui.markerButton.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        }
    }

    void selectSource(BleLink.Source source) {
        if (connectSource == source) {
            return;
        }
        connectSource = source;
        ui.advanced.setVisibility(View.GONE);
        connectionError = null;
        exportStatus = null;
        ui.map.clear();
        ui.updateTabColors(connectSource);
        render();
    }

    void confirmCalibration() {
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

    void confirmGyroCalibration() {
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

    void confirmFocCalibration() {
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

    void requestBatteryExemption() {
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
        ui.batteryStatus.setText(exempt ? "Battery optimization is disabled for this app."
                : "Allow the app to keep recording when Android enters idle mode.");
        ui.batteryButton.setEnabled(!exempt);
    }

    private void render() {
        CaptureService.State state = service == null ? null : service.state();
        if (state != null && state.linkActive() && connectSource != state.source()) {
            connectSource = state.source();
            ui.updateTabColors(connectSource);
        }
        boolean local = state != null && state.source() == connectSource;
        String link = local ? state.linkStatus() : state != null && state.linkActive()
                ? "Connection active in " + state.source().displayName : "Disconnected";
        if (state == null || !state.linkActive()) link = connectSource.displayName + "  ·  " + link;
        ui.linkStatus.setText(connectionError == null ? link : connectionError);
        String capture = local ? state.captureStatus() : "Connect to start recording.";
        ui.captureStatus.setText(exportStatus == null || state != null && state.recording() ? capture : exportStatus);
        ui.captureStatus.setTextColor(state != null && state.recording() ? 0xffff8585 : ConnectView.MUTED);
        ui.health.setText(local ? state.report().health() : "Disconnected");
        ui.stats.setText(local ? state.report().summary() : "");
        ui.rates.setText(local ? state.report().rates() : "Disconnected");
        if (service != null && local) {
            var frame = service.frame();
            ui.gauges.show(frame.position(), frame.lean(), frame.engine(), frame.vehicle());
        } else ui.gauges.show(null, null, null, null);
        ui.renderSamples(local ? state : null);
        ui.updateButtons(state, connectSource, exportBusy || exporting != null);
    }

    void pickReplayFile(int request) {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*");
        try {
            startActivityForResult(pick, request);
        } catch (ActivityNotFoundException error) {
            exportStatus = "Android’s file picker is unavailable.";
            render();
        }
    }

    void pickExport(File source) {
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
        if (requestCode == Firmware.PICK && updater != null) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null)
                updater.load(data.getData(), "local");
            else updater.cancel();
            return;
        }
        if (requestCode == REQUEST_IMPORT && resultCode == RESULT_OK && data != null && data.getData() != null) {
            ui.library.importLog(data.getData());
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

    @Override protected void onStart() {
        super.onStart();
        ui.map.setActive(ui.page == 0);
        bound = bindService(new Intent(this, CaptureService.class), connection, BIND_AUTO_CREATE);
        main.post(renderTick);
    }

    @Override protected void onResume() {
        super.onResume();
        renderBatteryStatus();
    }

    @Override protected void onStop() {
        ui.map.setActive(false);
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
        state.putInt("page", ui.page);
        state.putString("connect_source", connectSource.name());
        if (exporting != null) {
            state.putString("exporting", exporting.getName());
        }
    }

    @Override protected void onDestroy() {
        if (updater != null) updater.cancel();
        destroyed = true;
        ui.map.close();
        disk.shutdown();
        super.onDestroy();
    }
}
