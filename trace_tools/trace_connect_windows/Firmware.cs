using System.IO;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Storage.Streams;

namespace Mt07;

internal sealed class Firmware : Window
{
    const string Site = "https://trace.theiakos.com/ota/";
    readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(8) };
    readonly ProgressBar progress = new() { Height = 10, Maximum = 1 };
    readonly StackPanel options = new();
    readonly CancellationTokenSource stop = new();
    GattCharacteristic? pipe;
    GattDeviceService? service;
    int chunk;
    bool working;

    public Firmware(BluetoothLEDevice device)
    {
        Style = (Style)Application.Current.FindResource("DarkWindow");
        Title = "TRACE Core firmware";
        Width = 450;
        SizeToContent = SizeToContent.Height;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        var panel = new StackPanel { Margin = new Thickness(20) };
        Content = panel;
        panel.Children.Add(status);
        panel.Children.Add(progress);
        panel.Children.Add(options);
        foreach (string channel in new[] { "Stable", "Development", "Local file" })
        {
            var b = new Button { Content = channel };
            b.Click += async (_, _) => await Run(() => Install(channel));
            options.Children.Add(b);
        }
        var cancel = new Button { Content = "Cancel / close" };
        cancel.Click += (_, _) => Close();
        panel.Children.Add(cancel);
        Closing += (_, e) => { stop.Cancel(); e.Cancel = working; };
        Closed += (_, _) => service?.Dispose();
        Loaded += async (_, _) => await Run(async () => {
            var result = await device.GetGattServicesForUuidAsync(
                new Guid("54524345-4112-49a3-8142-dead00000001"), BluetoothCacheMode.Uncached).AsTask(stop.Token);
            service = result.Services.FirstOrDefault() ?? throw new IOException("USB migration required. No OTA service.");
            pipe = (await service.GetCharacteristicsForUuidAsync(
                new Guid("54524345-4112-49a3-8142-dead00000002"), BluetoothCacheMode.Uncached).AsTask(stop.Token)).Characteristics.Single();
            chunk = Math.Min(239, service.Session.MaxPduSize - 8);
            var (build, phase, _) = await Read();
            status.Text = $"Core build {build}. " + (phase switch {
                0 => "Normal operation. Hold the FUNC button at power-up for two seconds and release when the STAT LED is solid to update.",
                1 => "Maintenance ready. Use stable power and keep the engine off.",
                6 => "First boot checks pending. Check again in 15 seconds.",
                _ => "Restart in maintenance mode." });
            options.Visibility = phase == 1 ? Visibility.Visible : Visibility.Collapsed;
        });
    }

    async Task Run(Func<Task> action)
    {
        working = true;
        options.IsEnabled = false;
        try { await action(); }
        catch (Exception ex) { status.Text = ex.Message; }
        finally {
            working = false;
            options.IsEnabled = pipe != null;
            if (stop.IsCancellationRequested) Close();
        }
    }

    async Task<(uint build, uint phase, uint offset)> Read()
    {
        var result = await pipe!.ReadValueAsync(BluetoothCacheMode.Uncached).AsTask(stop.Token).WaitAsync(TimeSpan.FromSeconds(10));
        if (result.Status != GattCommunicationStatus.Success || result.Value.Length != 16) throw new IOException("Status unavailable.");
        using var r = DataReader.FromBuffer(result.Value);
        r.ByteOrder = ByteOrder.LittleEndian;
        if (r.ReadUInt32() != 1) throw new IOException("Unsupported OTA protocol.");
        return (r.ReadUInt32(), r.ReadUInt32(), r.ReadUInt32());
    }

    async Task Write(byte[] data, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        using var w = new DataWriter();
        w.WriteBytes(data);
        if (await pipe!.WriteValueAsync(w.DetachBuffer(), GattWriteOption.WriteWithResponse)
            .AsTask(token).WaitAsync(TimeSpan.FromSeconds(10)) != GattCommunicationStatus.Success)
            throw new IOException("Board refused the write.");
    }

    async Task WaitFor(uint phase, int offset)
    {
        for (int i = 0; i < 80; i++) {
            var (_, current, done) = await Read();
            if (current == phase && done == offset) return;
            if (current == 5 || done > offset) throw new IOException("Board rejected the image.");
            await Task.Delay(100, stop.Token);
        }
        throw new IOException("Timed out waiting for Core.");
    }

    GattCharacteristic? fast;
    readonly System.Threading.Channels.Channel<(uint Base, uint Next)> acks =
        System.Threading.Channels.Channel.CreateBounded<(uint, uint)>(8);

    void OnAck(GattCharacteristic sender, GattValueChangedEventArgs args)
    {
        if (args.CharacteristicValue.Length != 8) return;
        using var r = DataReader.FromBuffer(args.CharacteristicValue);
        r.ByteOrder = ByteOrder.LittleEndian;
        acks.Writer.TryWrite((r.ReadUInt32(), r.ReadUInt32()));
    }

    static uint Crc(byte[] bytes, int start)
    {
        uint crc = uint.MaxValue;
        for (int i = start; i < start + 4096; i++) {
            crc ^= bytes[i];
            for (int bit = 0; bit < 8; bit++)
                crc = (crc >> 1) ^ ((crc & 1) == 1 ? 0xedb88320u : 0u);
        }
        return ~crc;
    }

    async Task SendFast(byte[] packet)
    {
        using var w = new DataWriter();
        w.WriteBytes(packet);
        var result = await fast!.WriteValueAsync(w.DetachBuffer(), GattWriteOption.WriteWithoutResponse)
            .AsTask(stop.Token).WaitAsync(TimeSpan.FromSeconds(8)).ConfigureAwait(false);
        if (result != GattCommunicationStatus.Success) throw new IOException("Bluetooth write failed.");
    }

    async Task Blocks(byte[] image, IProgress<(int Done, string Text)> update)
    {
        var clock = System.Diagnostics.Stopwatch.StartNew();
        for (int pos = 0; pos < image.Length; pos += 4096) {
            int end = pos + 4096;
            uint crc = Crc(image, pos);
            for (int attempt = 0; ; attempt++) {
                if (attempt == 4) throw new IOException("Block retry limit reached.");
                for (int i = pos; i < end; i += chunk)
                    await SendFast([6, ..BitConverter.GetBytes(i), ..image[i..Math.Min(i + chunk, end)]]);
                await SendFast([7, ..BitConverter.GetBytes(pos), ..BitConverter.GetBytes(crc)]);
                using var limit = CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
                limit.CancelAfter(2000);
                uint next;
                try {
                    (uint Base, uint Next) ack;
                    do { ack = await acks.Reader.ReadAsync(limit.Token); } while (ack.Base != pos);
                    next = ack.Next;
                } catch (OperationCanceledException) when (!stop.IsCancellationRequested) {
                    next = (await Read()).offset;
                }
                if (next == end) break;
                if (next != pos) throw new IOException("Unexpected block offset.");
            }
            double speed = end / clock.Elapsed.TotalSeconds;
            update.Report((end, $"{end * 100.0 / image.Length:F1}% · {speed / 1000:F1} kB/s · {(image.Length-end)/speed:F0} s remaining"));
        }
    }

    async Task Install(string channel)
    {
        byte[] image;
        if (channel == "Local file") {
            var file = new OpenFileDialog { Filter = "Signed TRACE Core|*.bin" };
            if (file.ShowDialog(this) != true) return;
            if (new FileInfo(file.FileName).Length > 4194304) throw new IOException("Image too large.");
            image = await File.ReadAllBytesAsync(file.FileName, stop.Token);
        } else {
            using var http = new HttpClient(new HttpClientHandler { AllowAutoRedirect = false }) { MaxResponseContentBufferSize = 4194304 };
            using var doc = JsonDocument.Parse(await http.GetByteArrayAsync(Site + channel.ToLowerInvariant() + ".json", stop.Token));
            var m = doc.RootElement;
            if (!m.GetProperty("available").GetBoolean()) throw new IOException("No release available on this channel.");
            var id = m.GetProperty("build").GetUInt32();
            image = await http.GetByteArrayAsync(Site + id + ".bin", stop.Token);
            if (BitConverter.ToUInt32(image, 0) == 0 || !Convert.ToHexString(SHA256.HashData(image)).Equals(
                m.GetProperty("sha256").GetString(), StringComparison.OrdinalIgnoreCase) ||
                Encoding.ASCII.GetString(image, 48, 32).TrimEnd('\0') != id.ToString()) throw new IOException("Manifest mismatch.");
        }
        var (old, phase, _) = await Read();
        if (phase != 1 || image.Length < 8192 || image.Length % 4096 != 0 || image[0] != 0xe9 ||
            BitConverter.ToUInt16(image, 12) != 9 || image[^4096] != 0xe7 ||
            Encoding.ASCII.GetString(image, 80, 32).TrimEnd('\0') != "trace_core" ||
            !uint.TryParse(Encoding.ASCII.GetString(image, 48, 32).TrimEnd('\0'), out var target))
            throw new IOException("Requires a signed TRACE Core image and maintenance mode.");
        if (target < old) throw new IOException($"Downgrades are blocked. Installed build {old}.");
        bool reinstall = target == old;
        if (reinstall && old < 5) {
            status.Text = $"Build {old} is already installed. Reinstall requires Core build 5 or later.";
            return;
        }
        string prompt = reinstall ? $"Build {old} is already installed. Reinstall anyway?"
            : $"Install {channel} build {target} over {old}?";
        if (MessageBox.Show(this, prompt + " Confirm bench power and engine off.",
            Title, MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) != MessageBoxResult.Yes) return;
        options.IsEnabled = false;
        bool committed = false;
        try {
            if (chunk >= 160) {
                var chars = await service!.GetCharacteristicsForUuidAsync(
                    new Guid("54524345-4112-49a3-8142-dead00000003"), BluetoothCacheMode.Uncached).AsTask(stop.Token);
                fast = chars.Characteristics.FirstOrDefault();
                if (fast != null) {
                    fast.ValueChanged += OnAck;
                    if (await fast.WriteClientCharacteristicConfigurationDescriptorAsync(
                        GattClientCharacteristicConfigurationDescriptorValue.Notify).AsTask(stop.Token) != GattCommunicationStatus.Success)
                        throw new IOException("Cannot subscribe to block acknowledgements.");
                }
            }
            int begin = reinstall ? (fast == null ? 8 : 9) : (fast == null ? 1 : 5);
            await Write([(byte)begin, ..BitConverter.GetBytes(image.Length), ..BitConverter.GetBytes(target)], stop.Token);
            await WaitFor(2, 0);
            if (fast != null) {
                var update = new Progress<(int Done, string Text)>(p => {
                    progress.Value = (double)p.Done / image.Length;
                    status.Text = p.Text;
                });
                await Task.Run(() => Blocks(image, update), stop.Token);
            } else for (int offset = 0, n = 0; offset < image.Length;) {
                int end = Math.Min(offset + chunk, image.Length);
                await Write([2, ..BitConverter.GetBytes(offset), ..image[offset..end]], stop.Token);
                offset = end;
                if (++n % 8 == 0 || offset == image.Length) {
                    await WaitFor(2, offset);
                    progress.Value = (double)offset / image.Length;
                    status.Text = $"Sending build {target} · {progress.Value:P1}";
                }
            }
            status.Text = "Verifying signature on Core…";
            await Write([3], stop.Token);
            committed = true;
            await WaitFor(4, image.Length);
            status.Text = $"Rebooting. Reconnect in 15 seconds and confirm build {target} in normal operation.";
        } finally {
            if (fast != null) fast.ValueChanged -= OnAck;
            options.Visibility = Visibility.Collapsed;
            if (!committed) try { await Write([4], CancellationToken.None); } catch { /* Board also times out. */ }
        }
    }
}
