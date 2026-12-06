package org.mt07.telmod;

import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;

import java.util.ArrayDeque;
import java.util.Collections;
import java.util.UUID;

/** BLE central. All link state and listener calls are owned by the main thread. */
@SuppressLint("MissingPermission")
final class BleLink {
    interface Listener {
        void onState(String status, boolean active, boolean ready, boolean replayAvailable);
        void onSample(Telemetry.Sample sample);
    }

    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private final Context context;
    private final Listener listener;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ArrayDeque<BluetoothGattCharacteristic> subscriptions = new ArrayDeque<>();
    private BluetoothLeScanner scanner;
    private ScanCallback scan;
    private BluetoothGatt link;
    private BluetoothGattDescriptor pendingDescriptor;
    private boolean replayAvailable;
    private UUID serviceUuid;
    private String targetName = "MT07-BLE";
    private final Runnable timeout = () -> stop("Timed out. Check that " + targetName + " is nearby.");

    BleLink(Context context, Listener listener) {
        this.context = context.getApplicationContext();
        this.listener = listener;
    }

    void start(BluetoothAdapter adapter, boolean simulator) {
        if (scan != null || link != null) {
            return;
        }
        serviceUuid = simulator ? Telemetry.SIMULATOR_SERVICE : Telemetry.SERVICE;
        targetName = simulator ? "the Windows simulator" : "MT07-BLE";
        try {
            scanner = adapter.getBluetoothLeScanner();
            if (scanner == null) {
                stop("Bluetooth LE is unavailable.");
                return;
            }
            scan = new ScanCallback() {
                @Override public void onScanResult(int callbackType, ScanResult result) {
                    if (result.getScanRecord() != null
                            && (simulator || "MT07-BLE".equals(result.getScanRecord().getDeviceName()))) {
                        main.post(() -> {
                            if (scan == this) {
                                connect(result.getDevice());
                            }
                        });
                    }
                }

                @Override public void onScanFailed(int errorCode) {
                    main.post(() -> {
                        if (scan == this) {
                            stop("Bluetooth scan failed (" + errorCode + ").");
                        }
                    });
                }
            };
            ScanFilter filter = new ScanFilter.Builder()
                    .setServiceUuid(new ParcelUuid(serviceUuid)).build();
            var settings = new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                    .build();
            scanner.startScan(Collections.singletonList(filter), settings, scan);
            listener.onState("Searching for " + targetName + "…", true, false, false);
            main.postDelayed(timeout, 12_000);
        } catch (SecurityException | IllegalStateException error) {
            stop("Bluetooth scan unavailable. Check Bluetooth and Nearby devices permissions.");
        }
    }

    private void connect(BluetoothDevice device) {
        cancelScan();
        main.removeCallbacks(timeout);
        listener.onState("Connecting to " + targetName + "…", true, false, false);
        try {
            link = device.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE);
            if (link == null) {
                stop("Could not open the Bluetooth connection.");
                return;
            }
            main.postDelayed(timeout, 15_000);
        } catch (SecurityException error) {
            stop("Nearby devices permission is required.");
        }
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt gatt, int status, int state) {
            main.post(() -> {
                if (link != gatt) {
                    return;
                }
                if (status != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) {
                    stop(status == BluetoothGatt.GATT_SUCCESS ? "Disconnected."
                            : "Bluetooth connection failed (" + status + ").");
                } else if (state == BluetoothProfile.STATE_CONNECTED && !gatt.discoverServices()) {
                    stop("Could not discover the telemetry service.");
                }
            });
        }

        @Override public void onServicesDiscovered(BluetoothGatt gatt, int status) {
            main.post(() -> {
                if (link != gatt) {
                    return;
                }
                BluetoothGattService service = status == BluetoothGatt.GATT_SUCCESS
                        ? gatt.getService(serviceUuid) : null;
                BluetoothGattCharacteristic imu = service == null ? null
                        : service.getCharacteristic(Telemetry.IMU);
                BluetoothGattCharacteristic position = service == null ? null
                        : service.getCharacteristic(Telemetry.POSITION);
                if (imu == null || position == null) {
                    stop("The device did not expose the MT07 IMU and GPS streams.");
                    return;
                }
                subscriptions.add(imu);
                subscriptions.add(position);
                BluetoothGattCharacteristic gps = service.getCharacteristic(Telemetry.GPS);
                replayAvailable = gps != null;
                if (replayAvailable) {
                    subscriptions.add(gps);
                }
                subscribeNext();
            });
        }

        @Override public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor descriptor,
                                                int status) {
            main.post(() -> {
                if (link != gatt || pendingDescriptor == null
                        || !pendingDescriptor.getCharacteristic().getUuid().equals(
                                descriptor.getCharacteristic().getUuid())) {
                    return;
                }
                if (status == BluetoothGatt.GATT_SUCCESS) {
                    subscribeNext();
                } else {
                    stop("Could not enable telemetry notifications (" + status + ").");
                }
            });
        }

        @Override public void onCharacteristicChanged(BluetoothGatt gatt,
                BluetoothGattCharacteristic characteristic, byte[] value) {
            receive(gatt, characteristic.getUuid(), value.clone());
        }

        @Override @SuppressWarnings("deprecation")
        public void onCharacteristicChanged(BluetoothGatt gatt,
                BluetoothGattCharacteristic characteristic) {
            byte[] value = characteristic.getValue();
            if (value != null) {
                receive(gatt, characteristic.getUuid(), value.clone());
            }
        }
    };

    private void receive(BluetoothGatt gatt, UUID uuid, byte[] value) {
        main.post(() -> {
            if (link != gatt) {
                return;
            }
            try {
                listener.onSample(Telemetry.decode(uuid, value));
            } catch (IllegalArgumentException error) {
                stop(error.getMessage());
            }
        });
    }

    @SuppressWarnings("deprecation")
    private void subscribeNext() {
        BluetoothGattCharacteristic characteristic = subscriptions.poll();
        if (characteristic == null) {
            pendingDescriptor = null;
            main.removeCallbacks(timeout);
            listener.onState(replayAvailable ? "Connected to " + targetName
                    : "Connected. Update bletest firmware to enable recording.",
                    true, true, replayAvailable);
            return;
        }
        pendingDescriptor = characteristic.getDescriptor(CCCD);
        if (pendingDescriptor == null || !link.setCharacteristicNotification(characteristic, true)) {
            stop("A telemetry characteristic could not be subscribed.");
            return;
        }
        byte[] value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE;
        boolean queued;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            queued = link.writeDescriptor(pendingDescriptor, value) == BluetoothStatusCodes.SUCCESS;
        } else {
            queued = pendingDescriptor.setValue(value) && link.writeDescriptor(pendingDescriptor);
        }
        if (!queued) {
            stop("Could not start the BLE subscription.");
        }
    }

    private void cancelScan() {
        if (scan != null) {
            try {
                scanner.stopScan(scan);
            } catch (SecurityException | IllegalStateException ignored) {
                // Bluetooth may have been turned off while scanning.
            }
            scan = null;
        }
        scanner = null;
    }

    void stop(String status) {
        close();
        listener.onState(status, false, false, false);
    }

    void close() {
        main.removeCallbacks(timeout);
        cancelScan();
        subscriptions.clear();
        pendingDescriptor = null;
        replayAvailable = false;
        BluetoothGatt current = link;
        link = null;
        if (current != null) {
            try {
                current.close();
            } catch (SecurityException ignored) {
                // The user can revoke Nearby devices permission while connected.
            }
        }
    }
}
