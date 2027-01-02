using System.Buffers.Binary;
using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace Mt07;

internal static class SelfTest
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidOperationException(message);
    }
    private static Packet Packet(byte tag, uint time, Action<byte[]>? populate = null)
    {
        var data = new byte[Protocol.Size(tag)];
        BinaryPrimitives.WriteUInt32LittleEndian(data, time);
        populate?.Invoke(data);
        return Protocol.Decode(tag, data)!;
    }
    private static void Render(Window window, string name, int width, int height)
    {
        var root = (FrameworkElement)window.Content;
        if (root is System.Windows.Controls.Panel panel) panel.Background = window.Background;
        root.Measure(new Size(width, height));
        root.Arrange(new Rect(0, 0, width, height));
        root.UpdateLayout();
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(root);
        if (Environment.GetEnvironmentVariable("TRACE_CONNECT_TEST_DIR") is { } folder)
        {
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var output = File.Create(Path.Combine(folder, name + ".png"));
            encoder.Save(output);
        }
    }

    public static void Run()
    {
        string directory = Path.Combine(Path.GetTempPath(), "mt07-self-test-" + Guid.NewGuid());
        Directory.CreateDirectory(directory);
        try
        {
            Check(Protocol.Name(Source.Telemetry) == "TRACE-Core" && Protocol.Name(Source.BleTest) == "TRACE-BLE", "TRACE advertising names");
            Check(Protocol.MatchesName(Source.Telemetry, "TRACE-Core"), "Core discovery");
            Check(Protocol.MatchesName(Source.BleTest, "TRACE-BLE"), "BLE test discovery");
            Check(!Protocol.MatchesName(Source.Telemetry, "TRACE-BLE") && !Protocol.MatchesName(Source.BleTest, "TRACE-Core"), "Discovery source isolation");
            var imu = Packet(2, 100, p => BinaryPrimitives.WriteInt16LittleEndian(p.AsSpan(4), -123));
            Check(((Imu)imu.Value).Ax == -123, "IMU signed scale");
            Check(Protocol.Csv(imu, true)!.EndsWith(",1"), "CSV marker");
            Check(Protocol.Csv(imu, true)!.Split(',').Length == 20, "CSV width");
            var position = Packet(3, uint.MaxValue - 50, p =>
            {
                BinaryPrimitives.WriteInt32LittleEndian(p.AsSpan(4), 481234567);
                BinaryPrimitives.WriteInt32LittleEndian(p.AsSpan(8), 111234567);
                p[18] = 0x83; p[19] = 10;
            });
            Check(((Position)position.Value).Valid, "GPS validity");
            var engine = Packet(8, 30, p => { BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(4), 9000); p[6] = 2; p[7] = 1; });
            Check(((Engine)engine.Value).Rpm == 9000, "RPM decoding");
            var foc = Packet(11, 31, p =>
            {
                p[4] = 0xfe;
                BinaryPrimitives.WriteInt16LittleEndian(p.AsSpan(7), -130);
                p[13] = 5; p[14] = 1;
            });
            Check(foc.Value is Foc { Ax: -2, Gx: -130, State: 5, Applied: true }, "FOC signed offsets and status");
            var vehicle = Packet(12, 31, p =>
            {
                BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(4), 0x7ff);
                p[6] = 3 | (4 << 3); p[7] = 1 | (2 << 2) | 0x40;
                p[8] = 20; p[9] = 192; p[10] = 88;
                BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(11), 8750);
                BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(13), 8700);
                BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(15), 15836);
                BinaryPrimitives.WriteUInt16LittleEndian(p.AsSpan(17), 1155);
                p[19] = 72;
            });
            Check(vehicle.Value is Vehicle { EcuGear: 3, Tcs: 4, Pwr: 2, PwrDash: 3, VirtualBrake: null, Water: 90, Air: 25, RearKmh: 87.5, Aps: 50 }, "Vehicle CAN decoding");
            var inferred = (Vehicle)vehicle.Value;
            Check((inferred with { Mask = (ushort)(inferred.Mask | 0x0800) }).VirtualBrake == true, "Virtual brake validity");
            var can = new byte[25];
            BinaryPrimitives.WriteUInt64LittleEndian(can.AsSpan(4), 123456);
            BinaryPrimitives.WriteUInt32LittleEndian(can.AsSpan(12), 0x27C);
            can[16] = 2; can[17] = 0x12; can[18] = 0x34;
            Check(Protocol.CanRows(can)!.Value.Rows[0] == "123456,0000027C,false,Rx,0,2,12,34,00,00,00,00,00,00", "GVRET CSV");
            string binaryPath, canPath;
            using (var capture = new Capture(Source.BleTest, true, Packet(6, uint.MaxValue - 1000), directory))
            {
                binaryPath = capture.Path; canPath = capture.CanPath!;
                capture.Append(position);
                capture.Mark();
                capture.Append(Packet(4, uint.MaxValue - 10, p => { BinaryPrimitives.WriteInt16LittleEndian(p.AsSpan(4), 3200); p[8] = 3; }));
                capture.Append(engine);
                capture.Append(vehicle);
                capture.Append(Packet(4, 150));
                capture.AppendCan(can);
            }
            Check(File.ReadAllLines(canPath).Length == 2, "CAN recording");
            var log = ReplayLog.Read(binaryPath);
            Check(log.Duration == 201 && log.Markers.SequenceEqual(new long[] { 40 }), "Timestamp wrap and marker");
            Check(log.Frame(81).Engine?.Gear == 2 && log.Frame(81).Lean?.Roll == 3200, "Replay frame");
            Check(log.Frame(82).Vehicle?.RearKmh == 87.5, "Vehicle snapshot replay");
            string csvPath;
            using (var capture = new Capture(Source.Simulator, false, null, directory))
            {
                csvPath = capture.Path; capture.Mark(); capture.Append(imu);
                capture.Append(Packet(5, 120));
            }
            var csv = File.ReadAllLines(csvPath);
            Check(csv.Length == 3 && csv[0] == Protocol.CsvHeader && csv[1].EndsWith(",1"), "Simulator CSV recording");
            var wheel = log.Frame(82).Vehicle!;
            Check(SpeedReading.Select(wheel, null).Kmh == 87, "Front wheel precedence");
            Check(SpeedReading.Select(wheel with { Mask = 32 }, null).Kmh == 87.5, "Rear fallback");
            Check(SpeedReading.Select(null, new Position(0,0,0,0,2500,128,10)).Kmh == 90, "GNSS fallback");
            Check(SpeedReading.Select(null, null).Kmh == null, "Missing speed");
            var metrics = new RideMetrics();
            metrics.Observe(new Position(uint.MaxValue - 499,0,0,0,1000,128,10));
            metrics.Observe(new Position(500,0,0,0,1000,128,10));
            metrics.Observe(new Lean(1,-4200,500,3));
            metrics.Observe(new Lean(2,7000,0,0));
            Check(metrics.Summary.Contains(42.0.ToString("F1") + "° L") && !metrics.Summary.Contains("70"), "Ignore initializing attitude");
            // Instantiate native views so XAML resource and control initialization is covered.
            var main = new MainWindow();
            var replay = new ReplayWindow(log, "Test");
            Check(main.Background is SolidColorBrush mainBrush && mainBrush.Color == (Color)ColorConverter.ConvertFromString("#101419"), "Main dark background");
            Check(replay.Background is SolidColorBrush replayBrush && replayBrush.Color == (Color)ColorConverter.ConvertFromString("#101419"), "Replay dark background");
            var title = new System.Windows.Controls.TextBlock { Style = (Style)Application.Current.FindResource("SectionTitle") };
            Check(title.Foreground is SolidColorBrush titleBrush && titleBrush.Color == (Color)ColorConverter.ConvertFromString("#F3F7FA"), "Readable section titles");
            var gauge = new RideGauges();
            gauge.Update(new Lean(100, 3200, -350, 3), new Position(100, 480000000, 110000000, 220000, 2600, 0x83, 12),
                new Engine(100, 9250, 4, true), wheel);
            gauge.Measure(new Size(500, 430));
            gauge.Arrange(new Rect(0, 0, 500, 430));
            var bitmap = new RenderTargetBitmap(500, 430, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(gauge);
            Check(bitmap.PixelWidth == 500, "Native cockpit rendering");
            // At 500 DIPs the track spans x=12..488, with redline at x=428.5.
            int[] RasterAt(ushort rpm)
            {
                gauge.Update(null, null, new Engine(100, rpm, 4, true), null);
                gauge.UpdateLayout();
                var frame = new RenderTargetBitmap(500, 430, 96, 96, PixelFormats.Pbgra32);
                frame.Render(gauge);
                var pixels = new int[500 * 430];
                frame.CopyPixels(pixels, 500 * 4, 0);
                return pixels;
            }
            var below = RasterAt(10499);
            var limit = RasterAt(10500);
            bool RedReadout(int[] pixels) => Enumerable.Range(179, 38).Any(y =>
                Enumerable.Range(210, 110).Any(x => (pixels[y * 500 + x] & 0xffffff) == 0xff5265));
            Check(!RedReadout(below) && RedReadout(limit), "RPM readout turns red at 10500");
            int row = 266 * 500;
            Check(below[row + 433] != limit[row + 433] && (limit[row + 433] & 0xffffff) == 0xff5265
                && limit[row + 445] == below[row + 445], "First red segment lights at 10500 RPM");
            for (int i = 0; i < 48; i++)
            {
                int start = (int)(12 + 476.0 * i / 48);
                Check(limit[row + start] == 0 && limit[row + start + 5] != 0, $"RPM segment {i}");
            }
            for (int rpm = 500; rpm < 12000; rpm += 1000)
            {
                int x = (int)(12 + 476.0 * rpm / 12000);
                Check(limit[290 * 500 + x] == 0, $"Unexpected separator at {rpm} RPM");
            }
            string summary = log.Metrics.Summary;
            replay.Timeline.Value = 82;
            replay.Timeline.Value = 0;
            Check(log.Metrics.Summary == summary && replay.Stats.Text == summary, "Seek-independent statistics");
            gauge.Update(null, null, null, null);
            replay.Timeline.Value = 82;
            Render(replay, "review", 1060, 820);
            main.ConnectionStatus.Text = "TRACE Core   ·   Test data";
            main.ConnectButton.Content = "Disconnect";
            main.RecordButton.IsEnabled = true;
            main.CaptureStatus.Text = "Ready to record";
            main.Health.Text = "CAN  OK     ·     IMU  OK     ·     GNSS  waiting     ·     Attitude  OK";
            main.Gauges.Update(log.Frame(82).Lean, null, log.Frame(82).Engine, wheel);
            main.SessionStats.Text = summary;
            Render(main, "live", 1160, 770);
            main.Gauges.Update(log.Frame(82).Lean, null, new Engine(100, 10500, 2, true), wheel);
            Render(main, "compact", 760, 585);
            Check(System.Windows.Controls.Grid.GetRow(main.RoutePanel) == 1, "Narrow layout stacks the route");
            main.Nav2.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            Check(main.DevicePage.Visibility == Visibility.Visible && main.LivePage.Visibility == Visibility.Collapsed, "Device navigation");
            Render(main, "device", 900, 690);
            main.Nav3.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            Render(main, "diagnostics", 900, 690);
            if (Environment.GetEnvironmentVariable("TRACE_CONNECT_TEST_DIR") is { } folder)
            {
                File.Copy(binaryPath, Path.Combine(folder, "windows.mlog"), true);
                var android = ReplayLog.Read(Path.Combine(folder, "android.mlog"));
                Check(android.Partial && android.Duration == 5000 && android.Markers.SequenceEqual(new long[] { 250 }),
                    "Android truncated recording and marker");
                Check(android.Frame(250).Vehicle?.VirtualBrake == true && android.Frame(250).Lean?.Roll == -4200,
                    "Android inferred braking and lean");
                Check(android.Frame(4000).Vehicle == null && android.Frame(4000).Lean == null, "Stale tracks");
                Check(android.Metrics.Summary.Contains(42.0.ToString("F1") + "° L"), "Android summary");
            }
            replay.Close();
        }
        finally
        {
            // This path is uniquely created by the current test.
            Directory.Delete(directory, true);
        }
    }
}
