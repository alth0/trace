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
    public static void Run()
    {
        string directory = Path.Combine(Path.GetTempPath(), "mt07-self-test-" + Guid.NewGuid());
        Directory.CreateDirectory(directory);
        try
        {
            Check(Protocol.Name(Source.Telemetry) == "TurnScope-Core" && Protocol.Name(Source.BleTest) == "TurnScope-BLE", "TurnScope advertising names");
            Check(Protocol.MatchesName(Source.Telemetry, "TurnScope-Core") && Protocol.MatchesName(Source.Telemetry, "StreetScope-Core") && Protocol.MatchesName(Source.Telemetry, "MT07-LEAN"), "Core discovery compatibility");
            Check(Protocol.MatchesName(Source.BleTest, "TurnScope-BLE") && Protocol.MatchesName(Source.BleTest, "StreetScope-BLE") && Protocol.MatchesName(Source.BleTest, "MT07-BLE"), "BLE test discovery compatibility");
            Check(!Protocol.MatchesName(Source.Telemetry, "TurnScope-BLE") && !Protocol.MatchesName(Source.BleTest, "TurnScope-Core"), "Discovery source isolation");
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
            Check(vehicle.Value is Vehicle { EcuGear: 3, Tcs: 4, Pwr: 2, PwrDash: 3, Brake: true, Water: 90, Air: 25, RearKmh: 87.5, Aps: 50 }, "Vehicle CAN decoding");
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
                capture.Append(Packet(4, uint.MaxValue - 10, p => BinaryPrimitives.WriteInt16LittleEndian(p.AsSpan(4), 3200)));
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
            var decel = new DecelerationWindow();
            Check(decel.Update(1000, 100, null) == null, "Decel requires a time window");
            Check(Math.Abs(decel.Update(1200, 96.4, null)!.Value - 5) < 0.001, "Decel unit conversion");
            Check(decel.Update(1400, null, 90) == null, "Decel resets on wheel source change");
            Check(decel.Update(2000, null, 80) == null, "Decel resets on gaps");
            // Instantiate native views so XAML resource and control initialization is covered.
            var main = new MainWindow();
            var replay = new ReplayWindow(log, "Test");
            Check(main.Background is SolidColorBrush mainBrush && mainBrush.Color == (Color)ColorConverter.ConvertFromString("#101419"), "Main dark background");
            Check(replay.Background is SolidColorBrush replayBrush && replayBrush.Color == (Color)ColorConverter.ConvertFromString("#101419"), "Replay dark background");
            var title = new System.Windows.Controls.TextBlock { Style = (Style)Application.Current.FindResource("SectionTitle") };
            Check(title.Foreground is SolidColorBrush titleBrush && titleBrush.Color == (Color)ColorConverter.ConvertFromString("#F3F7FA"), "Readable section titles");
            var gauge = new RideGauges();
            gauge.Update(new Lean(100, 3200, -350, 3), new Position(100, 480000000, 110000000, 220000, 2600, 0x83, 12),
                new Engine(100, 9250, 4, true), new Battery(100, 14200, true));
            gauge.Measure(new Size(500, 430));
            gauge.Arrange(new Rect(0, 0, 500, 430));
            var bitmap = new RenderTargetBitmap(500, 430, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(gauge);
            Check(bitmap.PixelWidth == 500, "Native cockpit rendering");
            // Verify the Street view follows replay data and clears unavailable values.
            replay.Timeline.Value = 82;
            Check(replay.StreetDash.RpmValue.Text == "9000" && replay.StreetDash.GearValue.Text == "2"
                && replay.StreetDash.SpeedValue.Text == "87" && replay.StreetDash.PowerValue.Text == "3",
                "Street cockpit follows the replay cursor and prefers front wheel speed and dash PWR");
            replay.StreetDash.Update(new Position(100, 0, 0, 0, 2600, 0x83, 12),
                new Engine(100, 11000, 7, true), null, null);
            Check(replay.StreetDash.SpeedValue.Text == "94" && replay.StreetDash.SpeedSource.Text == "GPS SPEED"
                && replay.StreetDash.GearState.Text == "SHIFTING" && replay.StreetDash.Tachometer.Rpm == 11000,
                "Street cockpit GPS fallback and shift status");
            replay.StreetDash.Update(null, null, null, null);
            Check(replay.StreetDash.RpmValue.Text == "—" && replay.StreetDash.SpeedValue.Text == "—"
                && replay.StreetDash.GearValue.Text == "—" && replay.StreetDash.Tachometer.Rpm < 0,
                "Street cockpit clears unavailable telemetry");
            replay.Close();
        }
        finally
        {
            // This path is uniquely created by the current test.
            Directory.Delete(directory, true);
        }
    }
}
