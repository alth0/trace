using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using Microsoft.Win32;

namespace Mt07;

public partial class MainWindow : Window
{
    private void Firmware_Click(object sender, RoutedEventArgs e)
    {
        if (link?.Device is not { } device || capture != null || recordingTransition || connecting != null)
        {
            MessageBox.Show(this, "Connect to Core and stop recording first.");
            return;
        }
        new Firmware(device) { Owner = this }.ShowDialog();
    }

    private readonly object gate = new();
    private readonly Dictionary<byte, (Packet Packet, long Arrived)> latest = [];
    private readonly DispatcherTimer timer;
    private Source source = Source.Telemetry;
    private BleLink? link;
    private CancellationTokenSource? connecting;
    private Capture? capture;
    private bool canSubscribed, recordingTransition, closing;
    private byte calibrationPending;
    private long calibrationDeadline;
    private bool calibrationAcknowledged;

    [DllImport("kernel32.dll")]
    private static extern uint SetThreadExecutionState(uint flags);
    public MainWindow()
    {
        InitializeComponent();
        SourceInitialized += (_, _) => WindowAppearance.Apply(this);
        UpdateContext();
        timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        timer.Tick += (_, _) => RenderLive();
        timer.Start();
    }

    private void SelectSource(object sender, RoutedEventArgs e)
    {
        if (link != null || recordingTransition) return;
        source = Enum.Parse<Source>((string)((Button)sender).Tag);
        UpdateContext();
        Gauges.Reset(); Map.Reset();
    }
    private void UpdateContext()
    {
        foreach (var button in new[] { TelemetryTab, BletestTab, SimulatorTab })
        {
            button.Background = RideGauges.Brush((string)button.Tag == source.ToString() ? "#176A77" : "#293745");
            button.IsEnabled = link == null;
        }
        bool telemetry = source == Source.Telemetry;
        StreetDash.Visibility = CockpitCard.Visibility = MountCard.Visibility = GyroCard.Visibility = FocCard.Visibility = VehicleCard.Visibility = telemetry ? Visibility.Visible : Visibility.Collapsed;
        CanCaptureBox.Visibility = source == Source.BleTest ? Visibility.Visible : Visibility.Collapsed;
        CaptureFormat.Text = source == Source.Simulator ? "Raw IMU + GNSS CSV for offline EKF simulation" : "MotoLog binary recording (.mlog)";
    }

    private async void Connect_Click(object sender, RoutedEventArgs e)
    {
        if (link != null) { await DisconnectAsync("Disconnected"); return; }
        var current = new BleLink();
        var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        link = current; connecting = cancellation;
        current.Received += (tag, bytes) => OnPacket(current, tag, bytes);
        current.Disconnected += () => Dispatcher.BeginInvoke(new Action(async () =>
        {
            if (ReferenceEquals(link, current)) await DisconnectAsync("Bluetooth connection lost");
        }));
        ConnectButton.Content = "Cancel";
        ConnectionStatus.Text = "Connecting…";
        UpdateContext();
        try
        {
            await current.ConnectAsync(source, status =>
            {
                if (ReferenceEquals(link, current)) ConnectionStatus.Text = status;
            }, cancellation.Token);
            if (!ReferenceEquals(link, current)) return;
            ConnectionStatus.Text = "Connected · receiving telemetry";
            ConnectButton.Content = "Disconnect";
        }
        catch (Exception error)
        {
            BleDiagnostics.Log($"Connection failed: {error.Message} (0x{error.HResult:X8})");
            if (ReferenceEquals(link, current))
                await DisconnectAsync(error is OperationCanceledException ? "Connection timed out or cancelled" : error.Message);
        }
        finally
        {
            if (ReferenceEquals(connecting, cancellation)) connecting = null;
            cancellation.Dispose();
        }
    }
    private void CopyBleLog_Click(object sender, RoutedEventArgs e)
    {
        try { Clipboard.SetText(BleDiagnostics.Read()); }
        catch (Exception error) { MessageBox.Show(this, error.Message, "BLE diagnostic log"); }
    }
    private void OnPacket(BleLink sender, byte tag, byte[] bytes)
    {
        lock (gate)
        {
            if (!ReferenceEquals(sender, link)) return;
            if (tag == 7) { capture?.AppendCan(bytes); return; }
            if (Protocol.Decode(tag, bytes) is not { } packet) return;
            latest[tag] = (packet, Environment.TickCount64);
            capture?.Append(packet);
        }
    }
    private async Task DisconnectAsync(string status)
    {
        ConnectButton.IsEnabled = false;
        var current = link;
        connecting?.Cancel();
        lock (gate) { link = null; latest.Clear(); }
        calibrationPending = 0;
        canSubscribed = false;
        current?.Dispose();
        await StopRecordingAsync(false);
        ConnectButton.Content = "Connect";
        ConnectButton.IsEnabled = true;
        ConnectionStatus.Text = status;
        Gauges.Reset();
        Map.Reset();
        UpdateContext();
        RenderLive();
    }
    private T? Get<T>(byte tag, int maxAge = int.MaxValue) where T : class
    {
        return latest.TryGetValue(tag, out var item) && Environment.TickCount64 - item.Arrived <= maxAge ? item.Packet.Value as T : null;
    }
    private void RenderLive()
    {
        Imu? imu; Position? position; Lean? lean; Gps? gps; Engine? engine; Battery? battery; Vehicle? vehicle;
        Calibration? mounting; GyroCalibration? gyro; Foc? foc; Capture? recording;
        lock (gate)
        {
            imu = Get<Imu>(2, 2000); position = Get<Position>(3, 2000); lean = Get<Lean>(4, 2000);
            gps = Get<Gps>(5, 2000); engine = Get<Engine>(8, 1000); battery = Get<Battery>(10, 2000);
            vehicle = Get<Vehicle>(12, 1000);
            mounting = Get<Calibration>(6); gyro = Get<GyroCalibration>(9); foc = Get<Foc>(11); recording = capture;
        }
        Gauges.Update(lean, position, engine, battery);
        VehicleGauges.Update(vehicle, engine);
        StreetDash.Update(position, engine, vehicle, VehicleGauges.DecelReading);
        Map.Update(position, true);
        ImuText.Text = imu == null ? "Waiting for IMU data" :
            $"          X        Y        Z\nAccel {imu.Ax * 8.0 / 32768,8:F3} {imu.Ay * 8.0 / 32768,8:F3} {imu.Az * 8.0 / 32768,8:F3}\nGyro  {imu.Gx * 1000.0 / 32768,8:F2} {imu.Gy * 1000.0 / 32768,8:F2} {imu.Gz * 1000.0 / 32768,8:F2}";
        PositionText.Text = position == null ? "Waiting for GPS data" :
            $"Fix {position.Fix}  ·  Satellites {position.Satellites}\n" +
            (position.Valid ? $"{position.Lat:F7}, {position.Lon:F7}  ·  {position.Altitude / 1000.0:F1} m  ·  {position.Kmh:F1} km/h" : "Waiting for a valid position");
        GpsText.Text = gps == null ? "Waiting for GNSS data" :
            $"North    {gps.North / 1000.0,8:F3} m/s\nEast     {gps.East / 1000.0,8:F3} m/s\nAccuracy {gps.Accuracy / 1000.0,8:F3} m/s\n{(gps.Valid ? "Valid" : "Invalid")} · Epoch {gps.EpochFlags & 0x7fffffff} ms";
        MountStatus.Text = mounting == null ? "Calibration status unavailable" :
            $"{mounting.State switch { 0 => "Idle", 1 => "Collecting", 2 => "Reinitializing", 3 => "Saved", 4 => "Rejected", _ => "Unknown" }}\nRoll {mounting.Roll / 100.0:F2}°  ·  Pitch {mounting.Pitch / 100.0:F2}°  ·  Yaw {mounting.Yaw / 100.0:F2}°";
        GyroStatus.Text = gyro == null ? "Gyro trim status unavailable" :
            $"{gyro.State switch { 0 => "Factory trim", 1 => "Checking stationary", 2 => "Running CRT", 3 => "Saved to ESP32 NVS", 4 => "Rejected", 5 => "Restored from ESP32 NVS", _ => "Unknown" }}\nTrim {gyro.X:X2} / {gyro.Y:X2} / {gyro.Z:X2}  ·  {(gyro.Applied ? "Applied" : "Not applied")}";
        FocStatus.Text = foc == null ? (link?.Ready == true && !link.Has(11)
            ? "Update the board firmware to enable FOC." : "FOC status unavailable") :
            (foc.State switch
            {
                0 => "FOC pending. Place the module on a truly level, stationary surface.",
                1 => "Checking stationarity and level", 2 => "FOC running. Keep the module still and level.",
                3 => "FOC saved to ESP32 NVS", 4 => "FOC rejected or failed. Check level and motion.",
                5 => "Saved FOC restored", 6 => "Perform CRT before FOC", _ => "Unknown"
            }) + (foc.Applied ? $"\nAccel offsets: {foc.Ax} / {foc.Ay} / {foc.Az}\nGyro offsets: {foc.Gx} / {foc.Gy} / {foc.Gz}" : "");
        bool busy = mounting?.State is 1 or 2 || gyro?.State is 1 or 2 || foc?.State is 1 or 2;
        if (calibrationPending != 0)
        {
            if (busy) calibrationAcknowledged = true;
            if ((calibrationAcknowledged && !busy) || Environment.TickCount64 >= calibrationDeadline)
                calibrationPending = 0;
        }
        bool ready = link?.Ready == true;
        MountButton.IsEnabled = ready && link!.Has(6) && !busy && calibrationPending == 0;
        GyroButton.IsEnabled = ready && link!.Has(9) && !busy && calibrationPending == 0;
        FocButton.IsEnabled = ready && link!.Has(11) && gyro?.Applied == true && !busy && calibrationPending == 0;
        RecordButton.IsEnabled = !recordingTransition && (recording != null || ready);
        RecordButton.Content = recording == null ? "Start recording" : "Stop recording";
        MarkerButton.IsEnabled = recording != null && !recordingTransition;
        CanCaptureBox.IsEnabled = ready && link!.Has(7) && recording == null && !recordingTransition;
        if (recording != null)
        {
            CaptureStatus.Text = $"{Path.GetFileName(recording.Path)}\n{recording.Count:N0} telemetry packets" +
                (recording.CanPath == null ? "" : $" · {recording.CanCount:N0} CAN frames · {recording.CanDrops:N0} board drops");
            if (recording.Failure != null && !recordingTransition) _ = StopRecordingAsync(true);
        }
    }
    private async void Record_Click(object sender, RoutedEventArgs e)
    {
        if (recordingTransition) return;
        if (capture != null) { await StopRecordingAsync(true); return; }
        var current = link;
        if (current?.Ready != true) return;
        recordingTransition = true;
        RecordButton.IsEnabled = false;
        bool can = source == Source.BleTest && CanCaptureBox.IsChecked == true;
        try
        {
            if (can && !current.Has(7)) throw new IOException("CAN capture is unavailable on this firmware.");
            // Create the file before subscribing so the earliest CAN frames can be recorded.
            lock (gate)
            {
                capture = new Capture(source, can, latest.TryGetValue(6, out var item) ? item.Packet : null);
            }
            SetThreadExecutionState(0x80000001);
            if (can)
            {
                await current.SetCanAsync(true);
                if (!ReferenceEquals(current, link)) return;
                canSubscribed = true;
            }
        }
        catch (Exception error)
        {
            // Keep the telemetry file available even when CAN subscription fails.
            if (capture != null && can)
            {
                CaptureStatus.Text = "CAN capture unavailable: " + error.Message;
                MessageBox.Show(this, error.Message + "\nTelemetry recording is continuing.", "CAN capture", MessageBoxButton.OK, MessageBoxImage.Warning);
            }
            else
            {
                await StopRecordingAsync(false);
                CaptureStatus.Text = error.Message;
            }
        }
        finally { recordingTransition = false; RenderLive(); }
    }
    private async Task StopRecordingAsync(bool unsubscribe)
    {
        Capture? previous;
        lock (gate) { previous = capture; capture = null; }
        if (previous == null) return;
        recordingTransition = true;
        RecordButton.IsEnabled = MarkerButton.IsEnabled = false;
        if (unsubscribe && canSubscribed && link?.Ready == true)
        {
            try { await link.SetCanAsync(false); }
            catch (Exception error) { ConnectionStatus.Text = error.Message; }
        }
        canSubscribed = false;
        await Task.Run(previous.Dispose);
        SetThreadExecutionState(0x80000000);
        CaptureStatus.Text = previous.Failure ?? $"Saved {Path.GetFileName(previous.Path)}" +
            (previous.CanPath == null ? "" : $"\nSaved {Path.GetFileName(previous.CanPath)}");
        recordingTransition = false;
        RenderLive();
    }
    private void Mark_Click(object sender, RoutedEventArgs e)
    {
        lock (gate) capture?.Mark();
    }
    private async void CalibrateMount_Click(object sender, RoutedEventArgs e) => await Calibrate(6);
    private async void CalibrateGyro_Click(object sender, RoutedEventArgs e) => await Calibrate(9);
    private async void CalibrateFoc_Click(object sender, RoutedEventArgs e) => await Calibrate(11);
    private async Task Calibrate(byte tag)
    {
        if (link?.Ready != true) return;
        string title = tag switch { 9 => "Calibrate gyro (CRT)", 11 => "Calibrate accel and gyro (FOC)", _ => "Calibrate mounting" };
        string instructions = tag switch
        {
            9 => "Switch off the engine and keep the module completely stationary. CRT is saved to ESP32 NVS. A new CRT clears the previous FOC. Perform FOC afterwards.",
            11 => "Complete CRT first. Switch off the engine, physically verify that the module is truly level with sensor Z vertical, and keep it completely stationary throughout. Both offsets will be saved to ESP32 NVS.",
            _ => "Keep the motorcycle upright and completely stationary, with the engine off."
        };
        if (MessageBox.Show(this, instructions + "\n\nStart calibration?", title, MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        calibrationPending = tag;
        calibrationAcknowledged = false;
        calibrationDeadline = Environment.TickCount64 + 8000;
        RenderLive();
        try { await link.CalibrateAsync(tag); }
        catch (Exception error) { calibrationPending = 0; MessageBox.Show(this, error.Message, "Calibration"); }
    }
    private void Folder_Click(object sender, RoutedEventArgs e)
    {
        Directory.CreateDirectory(Capture.DirectoryPath);
        Process.Start(new ProcessStartInfo(Capture.DirectoryPath) { UseShellExecute = true });
    }
    private void Export_Click(object sender, RoutedEventArgs e)
    {
        Directory.CreateDirectory(Capture.DirectoryPath);
        var open = new OpenFileDialog { InitialDirectory = Capture.DirectoryPath, Filter = "MotoLog and CSV recordings|*.mlog;*.csv" };
        if (open.ShowDialog(this) != true) return;
        var save = new SaveFileDialog { FileName = Path.GetFileName(open.FileName), Filter = Path.GetExtension(open.FileName).Equals(".mlog", StringComparison.OrdinalIgnoreCase) ? "MotoLog recording|*.mlog" : "CSV recording|*.csv" };
        if (save.ShowDialog(this) != true) return;
        try { File.Copy(open.FileName, save.FileName, true); CaptureStatus.Text = "Exported " + Path.GetFileName(save.FileName); }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Export"); }
    }
    private async void Replay_Click(object sender, RoutedEventArgs e)
    {
        Directory.CreateDirectory(Capture.DirectoryPath);
        var open = new OpenFileDialog { InitialDirectory = Capture.DirectoryPath, Filter = "MotoLog recording|*.mlog" };
        if (open.ShowDialog(this) != true) return;
        try
        {
            var log = await Task.Run(() => ReplayLog.Read(open.FileName));
            new ReplayWindow(log, Path.GetFileName(open.FileName)) { Owner = this }.Show();
        }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Replay"); }
    }
    private void ZoomOut_Click(object sender, RoutedEventArgs e) => Map.Zoom(-1);
    private void ZoomIn_Click(object sender, RoutedEventArgs e) => Map.Zoom(1);
    private void Follow_Click(object sender, RoutedEventArgs e) => Map.Follow();
    private void MapOnline_Changed(object sender, RoutedEventArgs e) => Map?.Online(MapOnline.IsChecked == true);
    protected override async void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        if (!closing)
        {
            e.Cancel = true;
            closing = true;
            timer.Stop();
            await DisconnectAsync("Disconnected");
            _ = Dispatcher.BeginInvoke(new Action(Close));
        }
        base.OnClosing(e);
    }
}
