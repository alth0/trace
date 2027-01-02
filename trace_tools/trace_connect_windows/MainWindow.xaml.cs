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
        if (!CanStartOperation() || capture != null || source != Source.Telemetry || link?.Device is not { } device)
        {
            MessageBox.Show(this, "Connect to Core and stop recording first.");
            return;
        }
        updating = true;
        try { new Firmware(device) { Owner = this }.ShowDialog(); }
        finally { updating = false; RenderLive(); }
    }

    private readonly TelemetrySession session = new();
    private Capture? capture => session.Recording;
    private bool updating;
    private bool CanStartOperation() => link?.Ready == true && !recordingTransition && !updating
        && calibrationPending == 0 && !session.Read(true).Calibrating;

    private long nextDetails;
    private readonly DispatcherTimer timer;
    private Source source = Source.Telemetry;
    private BleLink? link;
    private CancellationTokenSource? connecting;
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
        Navigate(0);
        timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(40) };
        timer.Tick += (_, _) => RenderLive();
        RenderLive();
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
        AdvancedPanel.Visibility = Visibility.Collapsed;
        AdvancedButton.Visibility = MountCard.Visibility = GyroCard.Visibility = FocCard.Visibility = VehicleCard.Visibility = telemetry ? Visibility.Visible : Visibility.Collapsed;
        CanCaptureBox.Visibility = source == Source.BleTest ? Visibility.Visible : Visibility.Collapsed;
        CaptureFormat.Text = source switch
        {
            Source.Telemetry => "TRACE Core   ·   MotoLog",
            Source.BleTest => "BLE test   ·   MotoLog",
            _ => "Simulator   ·   IMU and GNSS CSV"
        };
    }

    private async void Connect_Click(object sender, RoutedEventArgs e)
    {
        if (link != null) { await DisconnectAsync("Disconnected"); return; }
        var current = new BleLink();
        var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        link = current; connecting = cancellation;
        session.Attach(current);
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
            ConnectionStatus.Text = "Connected";
            CaptureStatus.Text = "Ready to record";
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
    private async Task DisconnectAsync(string status)
    {
        ConnectButton.IsEnabled = false;
        nextDetails = 0;
        var current = link;
        connecting?.Cancel();
        link = null;
        session.Attach(null);
        calibrationPending = 0;
        canSubscribed = false;
        current?.Dispose();
        if (capture == null && !recordingTransition) CaptureStatus.Text = "Connect to start recording";
        nextDetails = 0;
        await StopRecordingAsync(false);
        ConnectButton.Content = "Connect";
        ConnectButton.IsEnabled = true;
        ConnectionStatus.Text = status;
        Gauges.Reset();
        Map.Reset();
        UpdateContext();
        RenderLive();
    }
    private void RenderLive()
    {
        bool ready = link?.Ready == true;
        var state = session.Read(ready);
        var position = state.Position;
        Gauges.Update(state.Lean, position, state.Engine, state.Vehicle);
        long now = Environment.TickCount64;
        if (now < nextDetails && calibrationPending == 0) return;
        nextDetails = now + 200;
        var imu = state.Imu;
        var gps = state.Gps;
        var mounting = state.Mount;
        var gyro = state.Gyro;
        var foc = state.Foc;
        var recording = capture;
        VehicleGauges.Update(state.Vehicle, state.Engine);
        Map.Update(position, true);
        Rates.Text = state.Rates;
        Supply.Text = state.Battery?.Valid == true ? $"Supply  {state.Battery.Millivolts / 1000.0:F1} V" : "Supply  —";
        Health.Text = state.Health + (state.Battery?.Valid == true ? $"     ·     {state.Battery.Millivolts / 1000.0:F1} V" : "");
        SessionStats.Text = state.Summary;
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
        bool busy = state.Calibrating;
        if (calibrationPending != 0)
        {
            if (busy) calibrationAcknowledged = true;
            if ((calibrationAcknowledged && !busy) || Environment.TickCount64 >= calibrationDeadline)
                calibrationPending = 0;
        }
        bool idle = ready && !busy && calibrationPending == 0 && !recordingTransition && !updating;
        bool maintain = idle && recording == null && source == Source.Telemetry;
        FirmwareButton.IsEnabled = maintain;
        MountButton.IsEnabled = maintain && link!.Has(6);
        GyroButton.IsEnabled = maintain && link!.Has(9);
        FocButton.IsEnabled = maintain && link!.Has(11) && gyro?.Applied == true;
        RecordButton.IsEnabled = !recordingTransition && (recording != null || idle);
        string action = recording == null ? "Start recording" : "Stop recording";
        if (!Equals(RecordButton.Content, action))
        {
            RecordButton.Content = action;
            RecordButton.Background = RideGauges.Brush(recording == null ? "#17675E" : "#963749");
            CaptureStatus.Foreground = recording == null ? (System.Windows.Media.Brush)FindResource("Muted") : RideGauges.Brush("#FF8585");
        }
        MarkerButton.IsEnabled = recording != null && !recordingTransition;
        CanCaptureBox.IsEnabled = ready && link!.Has(7) && recording == null && !recordingTransition;
        if (recording != null)
        {
            CaptureStatus.Text = $"●  Recording    {state.Elapsed:hh\\:mm\\:ss}    ·    {recording.Count:N0} packets" +
                (recording.CanPath == null ? "" : $" · {recording.CanCount:N0} CAN frames · {recording.CanDrops:N0} board drops");
            if (recording.Failure != null && !recordingTransition) _ = StopRecordingAsync(true);
        }
    }
    private async void Record_Click(object sender, RoutedEventArgs e)
    {
        if (recordingTransition || !RecordButton.IsEnabled) return;
        if (capture != null) { await StopRecordingAsync(true); return; }
        var current = link;
        if (current == null || !CanStartOperation()) return;
        recordingTransition = true;
        RecordButton.IsEnabled = false;
        bool can = source == Source.BleTest && CanCaptureBox.IsChecked == true;
        try
        {
            if (can && !current.Has(7)) throw new IOException("CAN capture is unavailable on this firmware.");
            // Create the file before subscribing so the earliest CAN frames can be recorded.
            session.Start(source, can);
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
        finally { recordingTransition = false; nextDetails = 0; RenderLive(); }
    }
    private async Task StopRecordingAsync(bool unsubscribe)
    {
        var previous = session.TakeRecording();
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
        nextDetails = 0;
        if (RecordingsPage.IsVisible) RefreshLibrary();
        RenderLive();
    }
    private void Mark_Click(object sender, RoutedEventArgs e)
    {
        session.Mark();
    }
    private async void CalibrateMount_Click(object sender, RoutedEventArgs e) => await Calibrate(6);
    private async void CalibrateGyro_Click(object sender, RoutedEventArgs e) => await Calibrate(9);
    private async void CalibrateFoc_Click(object sender, RoutedEventArgs e) => await Calibrate(11);
    private async Task Calibrate(byte tag)
    {
        if (!CanStartOperation() || capture != null || link == null) return;
        string title = tag switch { 9 => "Calibrate gyro (CRT)", 11 => "Calibrate accel and gyro (FOC)", _ => "Calibrate mounting" };
        string instructions = tag switch
        {
            9 => "Switch off the engine and keep the module completely stationary. CRT is saved to ESP32 NVS. A new CRT clears the previous FOC. Perform FOC afterwards.",
            11 => "Complete CRT first. Switch off the engine, physically verify that the module is truly level with sensor Z vertical, and keep it completely stationary throughout. Both offsets will be saved to ESP32 NVS.",
            _ => "Keep the motorcycle upright and completely stationary, with the engine off."
        };
        if (MessageBox.Show(this, instructions + "\n\nStart calibration?", title, MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        if (!CanStartOperation() || capture != null) return;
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
        Export(open.FileName);
    }
    private void Export(string path)
    {
        if (path == capture?.Path || path == capture?.CanPath) { MessageBox.Show(this, "Stop recording before exporting this file."); return; }
        var save = new SaveFileDialog { FileName = Path.GetFileName(path), Filter = Path.GetExtension(path).Equals(".mlog", StringComparison.OrdinalIgnoreCase) ? "MotoLog recording|*.mlog" : "CSV recording|*.csv" };
        if (save.ShowDialog(this) != true) return;
        try { File.Copy(path, save.FileName, true); LibraryStatus.Text = "Exported " + Path.GetFileName(save.FileName); }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Export"); }
    }
    private async void Replay_Click(object sender, RoutedEventArgs e)
    {
        Directory.CreateDirectory(Capture.DirectoryPath);
        var open = new OpenFileDialog { InitialDirectory = Capture.DirectoryPath, Filter = "MotoLog recording|*.mlog" };
        if (open.ShowDialog(this) != true) return;
        await Review(open.FileName);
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
