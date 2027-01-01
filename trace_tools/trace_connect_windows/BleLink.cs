using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Storage.Streams;

namespace Mt07;

internal sealed class BleLink : IDisposable
{
    private readonly Dictionary<byte, GattCharacteristic> characteristics = [];
    private readonly SemaphoreSlim operations = new(1, 1);
    private BluetoothLEDevice? device;
    internal BluetoothLEDevice? Device => device;
    private GattDeviceService? service;
    private GattSession? session;
    private volatile bool disposed;
    private volatile bool ready;
    public event Action<byte, byte[]>? Received;
    public event Action? Disconnected;
    public bool Has(byte tag) => characteristics.ContainsKey(tag);
    public bool Ready => ready && !disposed;

    private static async Task<T> Step<T>(string phase, Func<Task<T>> operation, Action<string> status,
        CancellationToken token, int seconds = 12, Action<T>? releaseLate = null)
    {
        token.ThrowIfCancellationRequested();
        status(phase);
        BleDiagnostics.Log(phase);
        var clock = Stopwatch.StartNew();
        // Some WinRT GATT calls can block even before returning their IAsyncOperation.
        // Keep both the call and its completion off the WPF dispatcher.
        Task<T> pending = Task.Run(operation);
        try
        {
            T value = await pending.WaitAsync(TimeSpan.FromSeconds(seconds), token);
            token.ThrowIfCancellationRequested();
            BleDiagnostics.Log($"Completed in {clock.ElapsedMilliseconds} ms");
            return value;
        }
        catch (TimeoutException error)
        {
            BleDiagnostics.Log($"Timed out after {seconds} s: {phase}");
            ReleaseWhenComplete(pending, releaseLate);
            throw new IOException($"{phase} timed out after {seconds}s. Check that the board is still available.", error);
        }
        catch (OperationCanceledException)
        {
            ReleaseWhenComplete(pending, releaseLate);
            throw;
        }
        catch (Exception error)
        {
            BleDiagnostics.Log($"{phase}: 0x{error.HResult:X8} {error.Message}");
            throw new IOException($"{phase}: {error.Message}", error);
        }
    }

    private static void ReleaseWhenComplete<T>(Task<T> pending, Action<T>? release)
    {
        _ = pending.ContinueWith(task =>
        {
            try
            {
                if (task.IsCompletedSuccessfully) release?.Invoke(task.Result);
                else if (task.IsFaulted) _ = task.Exception;
            }
            catch (Exception error) { BleDiagnostics.Log("Late BLE cleanup: " + error.Message); }
        }, TaskScheduler.Default);
    }

    public async Task ConnectAsync(Source source, Action<string> status, CancellationToken token)
    {
        BleDiagnostics.Log($"Connection to {source}", reset: true);
        var adapter = await Step("Opening Bluetooth adapter", () => BluetoothAdapter.GetDefaultAsync().AsTask(), status, token);
        if (adapter == null || !adapter.IsLowEnergySupported) throw new IOException("Bluetooth LE is unavailable on this PC.");
        status("Searching for " + (Protocol.Name(source) ?? "Simulator") + "…");
        var found = new TaskCompletionSource<(ulong Address, BluetoothAddressType Type)>(TaskCreationOptions.RunContinuationsAsynchronously);
        var observations = new ConcurrentDictionary<ulong, (bool Service, string Name, BluetoothAddressType Type)>();
        var watcher = new BluetoothLEAdvertisementWatcher { ScanningMode = BluetoothLEScanningMode.Active };
        watcher.Received += (_, args) =>
        {
            bool hasService = args.Advertisement.ServiceUuids.Contains(Protocol.Service(source));
            string name = args.Advertisement.LocalName;
            var seen = observations.AddOrUpdate(args.BluetoothAddress, (hasService, name, args.BluetoothAddressType),
                (_, old) => (old.Service || hasService, string.IsNullOrEmpty(name) ? old.Name : name,
                    args.BluetoothAddressType == BluetoothAddressType.Unspecified ? old.Type : args.BluetoothAddressType));
            if (seen.Service && Protocol.MatchesName(source, seen.Name))
                found.TrySetResult((args.BluetoothAddress, seen.Type));
        };
        watcher.Stopped += (_, args) =>
        {
            if (args.Error != BluetoothError.Success) found.TrySetException(new IOException("Bluetooth scan failed: " + args.Error));
        };
        (ulong Address, BluetoothAddressType Type) address;
        watcher.Start();
        try
        {
            try { address = await found.Task.WaitAsync(TimeSpan.FromSeconds(15), token); }
            catch (TimeoutException) { throw new IOException("No matching BLE advertisement in 15 seconds."); }
            BleDiagnostics.Log($"Advertisement found (address type {address.Type})");
            device = await Step("Opening advertised BLE device",
                () => (address.Type == BluetoothAddressType.Unspecified
                    ? BluetoothLEDevice.FromBluetoothAddressAsync(address.Address)
                    : BluetoothLEDevice.FromBluetoothAddressAsync(address.Address, address.Type)).AsTask(),
                status, token, releaseLate: result => result?.Dispose());
            if (device == null && address.Type != BluetoothAddressType.Unspecified)
                device = await Step("Opening BLE device using Windows address cache",
                    () => BluetoothLEDevice.FromBluetoothAddressAsync(address.Address).AsTask(),
                    status, token, releaseLate: result => result?.Dispose());
        }
        finally { watcher.Stop(); }
        if (device == null) throw new IOException("Could not open BLE device.");
        device.ConnectionStatusChanged += OnConnectionChanged;
        // Enumerate the service list first. Windows can reuse its attribute cache and
        // acquire missing entries from the peripheral. Retry with a fresh query if
        // the cached layout is incomplete (e.g. after changing firmware).
        var connectedDevice = device;
        foreach (var mode in new[] { BluetoothCacheMode.Cached, BluetoothCacheMode.Uncached })
        {
            var services = await Step($"Discovering GATT services ({mode})",
                () => connectedDevice.GetGattServicesAsync(mode).AsTask(), status, token, 18,
                result => { foreach (var entry in result.Services) entry.Dispose(); });
            BleDiagnostics.Log($"Service discovery: {services.Status} / ATT error {services.ProtocolError?.ToString("X2") ?? "none"} / {services.Services.Count} services");
            var entries = services.Services.ToArray();
            service = services.Status == GattCommunicationStatus.Success
                ? entries.FirstOrDefault(entry => entry.Uuid == Protocol.Service(source)) : null;
            foreach (var entry in entries)
                if (!ReferenceEquals(entry, service)) entry.Dispose();
            if (service == null) continue;
            var telemetryService = service;
            var result = await Step($"Discovering telemetry characteristics ({mode})",
                () => telemetryService.GetCharacteristicsAsync(mode).AsTask(), status, token);
            if (mode == BluetoothCacheMode.Cached && source == Source.Telemetry &&
                result.Status == GattCommunicationStatus.Success &&
                (!result.Characteristics.Any(c => c.Uuid == Protocol.Uuid(11)) ||
                 !result.Characteristics.Any(c => c.Uuid == Protocol.Uuid(12))))
            {
                // Firmware updates can add characteristics without changing the service UUID.
                // Refresh the characteristics, preserving a usable cached layout
                // if the peripheral still runs firmware without FOC.
                try
                {
                    var refreshed = await Step("Refreshing telemetry characteristics",
                        () => telemetryService.GetCharacteristicsAsync(BluetoothCacheMode.Uncached).AsTask(),
                        status, token);
                    if (refreshed.Status == GattCommunicationStatus.Success) result = refreshed;
                }
                catch (IOException error) { BleDiagnostics.Log(error.Message); }
            }
            BleDiagnostics.Log($"Characteristic discovery: {result.Status} / ATT error {result.ProtocolError?.ToString("X2") ?? "none"} / {result.Characteristics.Count} characteristics");
            if (result.Status == GattCommunicationStatus.Success)
            {
                foreach (byte tag in new byte[] { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 })
                {
                    var characteristic = result.Characteristics.FirstOrDefault(c => c.Uuid == Protocol.Uuid(tag));
                    if (characteristic != null) characteristics.Add(tag, characteristic);
                }
                if (HasRequired(source)) break;
            }
            characteristics.Clear();
            service.Dispose();
            service = null;
        }
        if (service == null || !HasRequired(source))
            throw new IOException("The device is missing required telemetry characteristics.");
        // The service already owns a GATT session. Avoid a second asynchronous
        // session lookup and an indefinite MaintainConnection request.
        var activeService = service;
        session = await Step("Opening telemetry GATT session",
            () => Task.FromResult(activeService.Session), status, token, releaseLate: result => result.Dispose());
        BleDiagnostics.Log($"GATT session {session.SessionStatus}, MTU {session.MaxPduSize}");
        foreach (byte tag in new byte[] { 2, 3, 5, 4, 8, 12, 6, 9, 10, 11 })
        {
            if (!characteristics.TryGetValue(tag, out var characteristic)) continue;
            characteristic.ValueChanged += OnValueChanged;
            bool required = tag is 2 or 3 || (tag == 4 && source == Source.Telemetry) || (tag == 5 && source != Source.Telemetry);
            if (!characteristic.CharacteristicProperties.HasFlag(GattCharacteristicProperties.Notify))
            {
                if (required) throw new IOException($"{CharacteristicName(tag)} does not support notifications.");
                characteristic.ValueChanged -= OnValueChanged;
                characteristics.Remove(tag);
                continue;
            }
            var subscribed = await Step($"Subscribing to {CharacteristicName(tag)}",
                () => characteristic.WriteClientCharacteristicConfigurationDescriptorAsync(GattClientCharacteristicConfigurationDescriptorValue.Notify).AsTask(),
                status, token);
            if (subscribed == GattCommunicationStatus.Success) continue;
            BleDiagnostics.Log($"{CharacteristicName(tag)} subscription: {subscribed}");
            if (required) throw new IOException($"{CharacteristicName(tag)} subscription failed: {subscribed}.");
            characteristic.ValueChanged -= OnValueChanged;
            characteristics.Remove(tag);
        }
        if (characteristics.TryGetValue(7, out var can)) can.ValueChanged += OnValueChanged;
        foreach (byte tag in new byte[] { 6, 9, 11 })
        {
            if (!characteristics.TryGetValue(tag, out var characteristic) ||
                !characteristic.CharacteristicProperties.HasFlag(GattCharacteristicProperties.Read)) continue;
            try
            {
                var read = await Step($"Reading {CharacteristicName(tag)}",
                    () => characteristic.ReadValueAsync(BluetoothCacheMode.Uncached).AsTask(), status, token, 5);
                if (read.Status == GattCommunicationStatus.Success) Received?.Invoke(tag, Copy(read.Value));
                else BleDiagnostics.Log($"{CharacteristicName(tag)} read: {read.Status}");
            }
            catch (IOException error) { BleDiagnostics.Log(error.Message); }
        }
        token.ThrowIfCancellationRequested();
        ready = true;
        BleDiagnostics.Log($"Connected, MTU {session.MaxPduSize}, subscribed characteristics {string.Join(", ", characteristics.Keys.Where(tag => tag != 7).Select(CharacteristicName))}");
        if (device.ConnectionStatus != BluetoothConnectionStatus.Connected) OnConnectionChanged(device, null);
    }

    private bool HasRequired(Source source) => Has(2) && Has(3) &&
        (source == Source.Telemetry ? Has(4) : Has(5));

    private static string CharacteristicName(byte tag) => tag switch
    {
        2 => "IMU", 3 => "GPS position", 4 => "lean", 5 => "GPS velocity",
        6 => "mounting calibration", 7 => "CAN", 8 => "engine", 9 => "gyro CRT", 10 => "battery", 11 => "FOC", 12 => "vehicle CAN",
        _ => $"characteristic {tag:X2}"
    };

    private static byte[] Copy(IBuffer value)
    {
        using var reader = DataReader.FromBuffer(value);
        var bytes = new byte[value.Length];
        reader.ReadBytes(bytes);
        return bytes;
    }
    private void OnValueChanged(GattCharacteristic sender, GattValueChangedEventArgs args)
    {
        if (disposed) return;
        byte tag = Convert.ToByte(sender.Uuid.ToString()[^2..], 16);
        Received?.Invoke(tag, Copy(args.CharacteristicValue));
    }
    private void OnConnectionChanged(BluetoothLEDevice sender, object? args)
    {
        BleDiagnostics.Log($"Bluetooth link status {sender.ConnectionStatus}");
        if (Ready && sender.ConnectionStatus == BluetoothConnectionStatus.Disconnected)
        {
            ready = false;
            Disconnected?.Invoke();
        }
    }
    public async Task SetCanAsync(bool enabled)
    {
        await operations.WaitAsync();
        try
        {
            if (!Ready || !characteristics.TryGetValue(7, out var can)) throw new IOException("CAN capture is unavailable.");
            if (enabled && session?.MaxPduSize < 28) throw new IOException("The negotiated BLE MTU is too small for CAN capture.");
            var status = await can.WriteClientCharacteristicConfigurationDescriptorAsync(enabled
                ? GattClientCharacteristicConfigurationDescriptorValue.Notify
                : GattClientCharacteristicConfigurationDescriptorValue.None).AsTask().WaitAsync(TimeSpan.FromSeconds(8));
            if (status != GattCommunicationStatus.Success) throw new IOException("CAN subscription failed: " + status);
        }
        finally { operations.Release(); }
    }
    public async Task CalibrateAsync(byte tag)
    {
        await operations.WaitAsync();
        try
        {
            if (!Ready || !characteristics.TryGetValue(tag, out var characteristic)) throw new IOException("Calibration is unavailable.");
            using var writer = new DataWriter();
            writer.WriteByte(1);
            var result = await characteristic.WriteValueWithResultAsync(writer.DetachBuffer(), GattWriteOption.WriteWithResponse).AsTask().WaitAsync(TimeSpan.FromSeconds(8));
            if (result.Status != GattCommunicationStatus.Success) throw new IOException("Calibration request failed: " + result.Status);
        }
        finally { operations.Release(); }
    }
    public void Dispose()
    {
        disposed = true;
        ready = false;
        var oldDevice = device;
        var oldService = service;
        var oldSession = session;
        var oldCharacteristics = characteristics.Values.ToArray();
        // Windows may hold an outstanding request even after the app times out.
        // Release references without making the UI wait for the OS Bluetooth stack.
        _ = Task.Run(() =>
        {
            try
            {
                if (oldDevice != null) oldDevice.ConnectionStatusChanged -= OnConnectionChanged;
                foreach (var characteristic in oldCharacteristics) characteristic.ValueChanged -= OnValueChanged;
                oldSession?.Dispose();
                oldService?.Dispose();
                oldDevice?.Dispose();
            }
            catch (Exception error) { BleDiagnostics.Log("BLE cleanup: " + error.Message); }
        });
    }
}
