using System.Diagnostics;
using System.Runtime.InteropServices;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Storage.Streams;

namespace Mt07BleSimulator;

internal static class BleServer
{
    public static async Task RunAsync(CancellationToken cancellation)
    {
        var adapter = await BluetoothAdapter.GetDefaultAsync();
        if (adapter is null || !adapter.IsLowEnergySupported || !adapter.IsPeripheralRoleSupported)
        {
            throw new InvalidOperationException(
                "Windows needs an enabled Bluetooth LE adapter that supports peripheral mode.");
        }

        GattServiceProviderResult registration = await GattServiceProvider.CreateAsync(BletestPackets.Service);
        if (registration.Error == BluetoothError.RadioNotAvailable)
        {
            throw new InvalidOperationException(
                "The Windows Bluetooth radio is unavailable. Turn on Bluetooth in Settings and try again.");
        }
        if (registration.Error != BluetoothError.Success)
        {
            throw new InvalidOperationException($"Could not create the BLE service ({registration.Error}).");
        }
        GattServiceProvider provider = registration.ServiceProvider;
        var ride = new SimulatedRide();
        Sample initial = ride.At(0, false);
        var imu = await Stream.CreateAsync(provider.Service, BletestPackets.Imu, BletestPackets.EncodeImu(initial));
        var position = await Stream.CreateAsync(provider.Service, BletestPackets.Position, BletestPackets.EncodePosition(initial));
        var gps = await Stream.CreateAsync(provider.Service, BletestPackets.Gps, BletestPackets.EncodeGps(initial));
        var ready = new TaskCompletionSource<(GattServiceProviderAdvertisementStatus Status, BluetoothError Error)>(
            TaskCreationOptions.RunContinuationsAsynchronously);
        provider.AdvertisementStatusChanged += (_, args) =>
        {
            // Windows can report Aborted with Success just before Started.
            if (args.Status is GattServiceProviderAdvertisementStatus.Started
                or GattServiceProviderAdvertisementStatus.StartedWithoutAllAdvertisementData
                || (args.Status == GattServiceProviderAdvertisementStatus.Aborted
                    && args.Error != BluetoothError.Success))
            {
                ready.TrySetResult((args.Status, args.Error));
            }
        };
        provider.StartAdvertising(new GattServiceProviderAdvertisingParameters
        {
            IsConnectable = true,
            IsDiscoverable = true,
        });
        try
        {
            var (status, error) = await ready.Task.WaitAsync(TimeSpan.FromSeconds(10), cancellation);
            if (status == GattServiceProviderAdvertisementStatus.Aborted)
            {
                throw new InvalidOperationException($"Windows could not start BLE advertising ({error}).");
            }
            Console.WriteLine("Advertising. Open TurnScope Connect and tap Connect to simulator.");
            if (status == GattServiceProviderAdvertisementStatus.StartedWithoutAllAdvertisementData)
            {
                Console.WriteLine("Windows reported incomplete advertising data. Stop other BLE advertising if scanning fails.");
            }
            Console.WriteLine("The ride begins with eight seconds at rest. Press Ctrl+C to stop.");
            await PublishAsync(provider, ride, imu, position, gps, cancellation);
        }
        finally
        {
            provider.StopAdvertising();
        }
    }

    private static async Task PublishAsync(GattServiceProvider provider, SimulatedRide ride,
        Stream imu, Stream position, Stream gps, CancellationToken cancellation)
    {
        var clock = Stopwatch.StartNew();
        double imuDue = 0;
        double gpsDue = 0;
        double? advertisingAbortedAt = null;
        bool wasSubscribed = false;
        while (true)
        {
            cancellation.ThrowIfCancellationRequested();
            double now = clock.Elapsed.TotalSeconds;
            bool subscribed = imu.HasSubscribers || position.HasSubscribers || gps.HasSubscribers;
            if (!subscribed && provider.AdvertisementStatus == GattServiceProviderAdvertisementStatus.Aborted)
            {
                advertisingAbortedAt ??= now;
                if (now - advertisingAbortedAt.Value >= 3)
                {
                    throw new InvalidOperationException("Windows stopped BLE advertising.");
                }
            }
            else
            {
                advertisingAbortedAt = null;
            }
            if (subscribed != wasSubscribed)
            {
                Console.WriteLine(subscribed ? "Notifications subscribed. Starting the simulated ride."
                    : "Client disconnected. Waiting to start a new ride.");
                wasSubscribed = subscribed;
            }
            Sample sample = ride.At(now, subscribed);
            if (now >= imuDue)
            {
                await imu.PublishAsync(BletestPackets.EncodeImu(sample));
                imuDue = NextDue(now, 60);
            }
            if (now >= gpsDue)
            {
                await position.PublishAsync(BletestPackets.EncodePosition(sample));
                await gps.PublishAsync(BletestPackets.EncodeGps(sample));
                gpsDue = NextDue(now, 10);
            }
            // If Windows or the link falls behind, resume with fresh data.
            double waitMs = (Math.Min(imuDue, gpsDue) - clock.Elapsed.TotalSeconds) * 1000;
            await Task.Delay(TimeSpan.FromMilliseconds(Math.Max(1, Math.Ceiling(waitMs))), cancellation);
        }
    }

    private static double NextDue(double now, int hertz) => (Math.Floor(now * hertz) + 1) / hertz;

    private sealed class Stream
    {
        private readonly GattLocalCharacteristic characteristic;
        private byte[] latest;

        private Stream(GattLocalCharacteristic characteristic, byte[] initial)
        {
            this.characteristic = characteristic;
            latest = initial;
            characteristic.ReadRequested += ReadRequested;
        }

        public bool HasSubscribers => characteristic.SubscribedClients.Count != 0;

        public static async Task<Stream> CreateAsync(GattLocalService service, Guid uuid, byte[] initial)
        {
            var result = await service.CreateCharacteristicAsync(uuid, new GattLocalCharacteristicParameters
            {
                CharacteristicProperties = GattCharacteristicProperties.Read | GattCharacteristicProperties.Notify,
                ReadProtectionLevel = GattProtectionLevel.Plain,
            });
            if (result.Error != BluetoothError.Success)
            {
                throw new InvalidOperationException($"Could not register characteristic {uuid} ({result.Error}).");
            }
            return new Stream(result.Characteristic, initial);
        }

        public async Task PublishAsync(byte[] payload)
        {
            Volatile.Write(ref latest, payload);
            if (HasSubscribers)
            {
                try
                {
                    await characteristic.NotifyValueAsync(Buffer(payload));
                }
                catch (COMException) when (!HasSubscribers)
                {
                    // The client disconnected between the check and send.
                }
            }
        }

        private async void ReadRequested(GattLocalCharacteristic sender, GattReadRequestedEventArgs args)
        {
            var deferral = args.GetDeferral();
            try
            {
                var request = await args.GetRequestAsync();
                if (request is not null)
                {
                    request.RespondWithValue(Buffer(Volatile.Read(ref latest)));
                }
            }
            catch (COMException)
            {
                // The client may have disconnected during the read.
            }
            catch (OperationCanceledException)
            {
                // Windows canceled the request before the response was ready.
            }
            finally
            {
                deferral.Complete();
            }
        }

        private static IBuffer Buffer(byte[] bytes)
        {
            using var writer = new DataWriter();
            writer.WriteBytes(bytes);
            return writer.DetachBuffer();
        }
    }
}
