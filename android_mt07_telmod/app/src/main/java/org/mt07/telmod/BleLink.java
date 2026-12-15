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
    enum Source {
        LEAN("Telemetry module", "MT07-LEAN"),
        BLETEST("bletest", "MT07-BLE"),
        SIMULATOR("Simulator", null);

        final String displayName;
        final String advertisedName;

        Source(String displayName, String advertisedName) {
            this.displayName = displayName;
            this.advertisedName = advertisedName;
        }
    }

    interface Listener {
        void onState(String status, boolean active, boolean ready, boolean replayAvailable);
        void onPacket(Telemetry.Packet packet);
        void onCalibrationWrite(boolean accepted);
        void onCanBatch(CanPacket.Batch batch);
        void onCanSubscription(boolean enabled, boolean success);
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
    private boolean readingCalibration;
    private BluetoothGattCharacteristic calibration;
    private boolean writingCalibration;
    private BluetoothGattCharacteristic can;
    private int mtu = 23;
    private boolean waitingForMtu;
    private boolean canRequested;
    private boolean canSubscribed;
    private Boolean canWriteTarget;
    private UUID serviceUuid;
    private Source source = Source.LEAN;
    private final Runnable timeout = () -> stop("Timed out. Check that " + source.displayName + " is nearby.");
    private final Runnable canTimeout = () -> stop("CAN subscription timed out. Reconnect to bletest.");

    BleLink(Context context, Listener listener) {
        this.context = context.getApplicationContext();
        this.listener = listener;
    }

    void start(BluetoothAdapter adapter, Source source) {
        if (scan != null || link != null) {
            return;
        }
        serviceUuid = source == Source.SIMULATOR ? Telemetry.SIMULATOR_SERVICE : Telemetry.SERVICE;
        this.source = source;
        try {
            scanner = adapter.getBluetoothLeScanner();
            if (scanner == null) {
                stop("Bluetooth LE is unavailable.");
                return;
            }
            scan = new ScanCallback() {
                @Override public void onScanResult(int callbackType, ScanResult result) {
                    if (result.getScanRecord() != null
                            && (source == Source.SIMULATOR
                                || source.advertisedName.equals(result.getScanRecord().getDeviceName()))) {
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
            listener.onState("Searching for " + source.displayName + "…", true, false, false);
            main.postDelayed(timeout, 12_000);
        } catch (SecurityException | IllegalStateException error) {
            stop("Bluetooth scan unavailable. Check Bluetooth and Nearby devices permissions.");
        }
    }

    private void connect(BluetoothDevice device) {
        cancelScan();
        main.removeCallbacks(timeout);
        listener.onState("Connecting to " + source.displayName + "…", true, false, false);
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
                if (source == Source.LEAN) {
                    BluetoothGattCharacteristic lean = service.getCharacteristic(Telemetry.LEAN);
                    if (lean == null) {
                        stop("The device did not expose a lean estimate.");
                        return;
                    }
                    subscriptions.add(lean);
                    BluetoothGattCharacteristic engine = service.getCharacteristic(Telemetry.ENGINE);
                    if (engine != null) {
                        subscriptions.add(engine);
                    }
                    calibration = service.getCharacteristic(Telemetry.CALIBRATION);
                    if (calibration != null) {
                        subscriptions.add(calibration);
                    }
                }
                if (source == Source.BLETEST) {
                    can = service.getCharacteristic(CanPacket.CHARACTERISTIC);
                }
                waitingForMtu = can != null && mtu < CanPacket.MIN_MTU && gatt.requestMtu(247);
                if (!waitingForMtu) {
                    subscribeNext();
                }
            });
        }

        @Override public void onMtuChanged(BluetoothGatt gatt, int negotiated, int status) {
            main.post(() -> {
                if (gatt != link) {
                    return;
                }
                if (status == BluetoothGatt.GATT_SUCCESS) {
                    mtu = negotiated;
                }
                if (waitingForMtu) {
                    waitingForMtu = false;
                    subscribeNext();
                }
            });
        }

        @Override public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor descriptor,
                                                int status) {
            main.post(() -> {
                if (link != gatt) {
                    return;
                }
                UUID uuid = descriptor.getCharacteristic().getUuid();
                if (CanPacket.CHARACTERISTIC.equals(uuid)) {
                    finishCanWrite(status == BluetoothGatt.GATT_SUCCESS);
                    return;
                }
                if (pendingDescriptor == null
                        || !pendingDescriptor.getCharacteristic().getUuid().equals(uuid)) {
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

        @Override public void onCharacteristicRead(BluetoothGatt gatt,
                BluetoothGattCharacteristic characteristic, byte[] value, int status) {
            finishCalibrationRead(gatt, characteristic.getUuid(), value.clone(), status);
        }

        @Override @SuppressWarnings("deprecation")
        public void onCharacteristicRead(BluetoothGatt gatt,
                BluetoothGattCharacteristic characteristic, int status) {
            byte[] value = characteristic.getValue();
            finishCalibrationRead(gatt, characteristic.getUuid(),
                    value == null ? null : value.clone(), status);
        }

        @Override public void onCharacteristicWrite(BluetoothGatt gatt,
                BluetoothGattCharacteristic characteristic, int status) {
            main.post(() -> {
                if (gatt == link && writingCalibration
                        && Telemetry.CALIBRATION.equals(characteristic.getUuid())) {
                    writingCalibration = false;
                    listener.onCalibrationWrite(status == BluetoothGatt.GATT_SUCCESS);
                }
            });
        }
    };

    private void finishCalibrationRead(BluetoothGatt gatt, UUID uuid, byte[] value, int status) {
        main.post(() -> {
            if (link != gatt || !readingCalibration || !Telemetry.CALIBRATION.equals(uuid)) {
                return;
            }
            readingCalibration = false;
            if (status == BluetoothGatt.GATT_SUCCESS && value != null) {
                deliver(uuid, value);
            }
            if (link == gatt) {
                ready();
            }
        });
    }

    private void receive(BluetoothGatt gatt, UUID uuid, byte[] value) {
        main.post(() -> {
            if (link == gatt) {
                deliver(uuid, value);
            }
        });
    }

    private void deliver(UUID uuid, byte[] value) {
        try {
            if (CanPacket.CHARACTERISTIC.equals(uuid)) {
                if (canRequested) {
                    listener.onCanBatch(CanPacket.decode(value));
                }
            } else {
                listener.onPacket(new Telemetry.Packet(uuid, value));
            }
        } catch (IllegalArgumentException error) {
            stop(error.getMessage());
        }
    }

    private void ready() {
        main.removeCallbacks(timeout);
        listener.onState(replayAvailable ? "Connected to " + source.displayName
                : "Connected to " + source.displayName + ". Update its firmware to enable replay.",
                true, true, replayAvailable);
    }

    boolean canCalibrate() {
        return link != null && calibration != null && pendingDescriptor == null
                && !readingCalibration && !writingCalibration;
    }

    boolean canCaptureCan() {
        return link != null && can != null && can.getDescriptor(CCCD) != null
                && mtu >= CanPacket.MIN_MTU;
    }

    void setCanCapture(boolean enabled) {
        canRequested = enabled;
        syncCanSubscription();
    }

    private void syncCanSubscription() {
        if (canWriteTarget != null || canRequested == canSubscribed) {
            return;
        }
        boolean enable = canRequested;
        canWriteTarget = enable;
        boolean queued = false;
        try {
            if (canCaptureCan()) {
                BluetoothGattDescriptor cccd = can.getDescriptor(CCCD);
                byte[] value = enable ? BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                        : BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE;
                // Keep routing callbacks until the remote disable write has completed.
                queued = (!enable || link.setCharacteristicNotification(can, true))
                        && writeDescriptor(cccd, value);
            }
        } catch (SecurityException ignored) {
            // Report the failed subscription through the normal completion path.
        }
        if (queued) {
            main.postDelayed(canTimeout, 5_000);
        } else {
            finishCanWrite(false);
        }
    }

    private void finishCanWrite(boolean success) {
        if (canWriteTarget == null) {
            return;
        }
        main.removeCallbacks(canTimeout);
        boolean enabled = canWriteTarget;
        canWriteTarget = null;
        if (success) {
            canSubscribed = enabled;
        } else if (enabled) {
            canRequested = false;
        } else {
            stop("Could not stop CAN notifications. Reconnect to bletest.");
            return;
        }
        if (!canSubscribed && link != null && can != null) {
            try {
                link.setCharacteristicNotification(can, false);
            } catch (SecurityException ignored) {
                // Nearby devices permission was revoked.
            }
        }
        listener.onCanSubscription(enabled, success);
        syncCanSubscription();
    }

    @SuppressWarnings("deprecation")
    boolean requestCalibration() {
        if (!canCalibrate()) {
            return false;
        }
        byte[] value = {1};
        int writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT;
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                writingCalibration = link.writeCharacteristic(calibration, value, writeType)
                        == BluetoothStatusCodes.SUCCESS;
            } else {
                calibration.setWriteType(writeType);
                writingCalibration = calibration.setValue(value) && link.writeCharacteristic(calibration);
            }
        } catch (SecurityException error) {
            return false;
        }
        return writingCalibration;
    }

    private void subscribeNext() {
        BluetoothGattCharacteristic characteristic = subscriptions.poll();
        if (characteristic == null) {
            pendingDescriptor = null;
            readingCalibration = calibration != null && link.readCharacteristic(calibration);
            if (!readingCalibration) {
                ready();
            }
            return;
        }
        pendingDescriptor = characteristic.getDescriptor(CCCD);
        if (pendingDescriptor == null || !link.setCharacteristicNotification(characteristic, true)) {
            stop("A telemetry characteristic could not be subscribed.");
            return;
        }
        byte[] value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE;
        if (!writeDescriptor(pendingDescriptor, value)) {
            stop("Could not start the BLE subscription.");
        }
    }

    @SuppressWarnings("deprecation")
    private boolean writeDescriptor(BluetoothGattDescriptor descriptor, byte[] value) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            return link.writeDescriptor(descriptor, value) == BluetoothStatusCodes.SUCCESS;
        }
        return descriptor.setValue(value) && link.writeDescriptor(descriptor);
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
        main.removeCallbacks(canTimeout);
        cancelScan();
        subscriptions.clear();
        pendingDescriptor = null;
        calibration = null;
        readingCalibration = false;
        writingCalibration = false;
        can = null;
        mtu = 23;
        waitingForMtu = false;
        canRequested = false;
        canSubscribed = false;
        canWriteTarget = null;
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
