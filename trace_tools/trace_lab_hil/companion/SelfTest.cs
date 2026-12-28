using System.Windows;
using System.Buffers.Binary;
using System.Diagnostics;
using Mt07;

namespace Mt07Hil;

internal static class SelfTest
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidOperationException(message);
    }
    public static void Run()
    {
        var model = new HilModel();
        Check(model.TargetRate == 283, "Nominal rate");
        model.Rpm.Value = 6000;
        model.RearSpeed.Value = 87.5;
        model.FrontSpeed.Value = 80;
        model.Aps.Value = 50;
        string command = model.CommandBody(true, 7, 3, 1, 2, 1, true, true, 0x60);
        string[] fields = command.Split(' ');
        Check(fields.Length == 29 && fields[0] == "1" && fields[1] == "511" &&
            fields[2] == "15360" && fields[14] == "8750" && fields[15] == "8000" &&
            fields[5] == "1" && fields[6] == "2" && fields[19] == "1" &&
            fields[16] == "15836" && fields[20] == "7:0000000440003000", "Serial body encoding");
        foreach (var values in new[] { (3, 1, 1), (-1, 1, 1), (2, 3, 1), (2, 1, 3), (2, 0, 1) })
        {
            try
            {
                _ = model.CommandBody(true, 0, 0, values.Item1, values.Item2, values.Item3, false, false, 0x60);
                throw new InvalidOperationException("Out-of-range ride mode accepted");
            }
            catch (FormatException) { }
        }
        model.Frames[0].Enabled = false;
        Check(model.TargetRate == 183, "Per-frame enable");
        model.Frames[0].Dlc = 6;
        try
        {
            model.CommandBody(true, 0, 0, 2, 2, 2, false, false, 0x60);
            throw new InvalidOperationException("Bad DLC accepted");
        }
        catch (FormatException) { }
        var status = HilStatus.Parse(("STAT 1000 2 1 511 0 0 0 0 " +
            string.Join(" ", Enumerable.Range(0, 9).Select(_ => "100 1 2"))).Split(' '));
        Check(status?.Frames.Length == 9 && status.Frames[0].Sent == 100, "Status parsing");
        TestValidation();
        TestRpmSweep();
        var decel = new DecelerationWindow();
        Check(decel.Update(1000, 100, null) == null, "Decel needs history");
        Check(Math.Abs(decel.Update(1200, 96.4, null)!.Value - 5) < 0.001, "5 m/s² speed ramp");
        Check(decel.Update(1400, null, 90) == null, "Decel wheel source reset");
        var main = new MainWindow();
        Check(main.Pwr.Items.Count == 2 && main.DashPwr.Items.Count == 2 && main.Tcs.Items.Count == 3, "Integer ride mode controls");
        Check(main.Background is System.Windows.Media.SolidColorBrush brush &&
              brush.Color.ToString() == "#FF101419", "Dark window");
        var validation = new ValidationWindow(main);
        Check(validation.Background is System.Windows.Media.SolidColorBrush validationBrush &&
              validationBrush.Color.ToString() == "#FF101419", "Validation window");
        var street = new StreetWindow(main);
        Check(street.GearValue.Text == "N" && street.SpeedValue.Text == "0" && street.Tachometer.Rpm == 0, "Street cockpit preview");
        var streetData = StreetData.FromCommand(ExpectedCan.FromBody(new ScenarioStep
        {
            Rpm = 6800, Gear = 4, EcuGear = 4, FrontKmh = 108, RearKmh = 109, Coolant = 78,
            Air = 24, Pwr = 2, DashPwr = 1, Tcs = 2
        }.CommandBody()), 5.4);
        street.Display(streetData);
        Check(street.GearValue.Text == "4" && street.SpeedValue.Text == "108" && street.Tachometer.Rpm == 6800 && street.PowerValue.Text == "1" && street.DecelValue.Text == "5.4", "Street cockpit follows command and deceleration");
        if (Environment.GetEnvironmentVariable("MT07_HIL_FPS_TEST") is { } fpsReport)
        {
            // Exercise the real render callback and the moving gauge without
            // opening a visible test window or connecting to any hardware.
            street.Opacity = 0;
            street.ShowActivated = false;
            street.ShowInTaskbar = false;
            street.Show();
            var elapsed = Stopwatch.StartNew();
            var frame = new System.Windows.Threading.DispatcherFrame();
            var updates = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(50) };
            var generator = (HilModel)main.DataContext;
            updates.Tick += (_, _) =>
            {
                generator.Rpm.Value = 6000 + 5000 * Math.Sin(elapsed.Elapsed.TotalSeconds * 3);
                if (elapsed.Elapsed.TotalSeconds >= 2.5) frame.Continue = false;
            };
            updates.Start();
            System.Windows.Threading.Dispatcher.PushFrame(frame);
            updates.Stop();
            string rate = street.RenderRate.Text;
            street.Hide();
            System.IO.File.WriteAllText(fpsReport, rate);
            Check(rate != "— FPS", "Street render callback delivered frames");
            street.Display(streetData);
        }
        if (Environment.GetEnvironmentVariable("MT07_HIL_PREVIEW") is { } preview &&
            main.Content is FrameworkElement content)
        {
            main.Content = null;
            var surface = new System.Windows.Controls.Border
            {
                Background = main.Background, Child = content, DataContext = main.DataContext
            };
            const int width = 1260, height = 900;
            surface.Measure(new Size(width, height));
            surface.Arrange(new Rect(0, 0, width, height));
            surface.UpdateLayout();
            var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap(width, height, 96, 96,
                System.Windows.Media.PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));
            using var stream = System.IO.File.Create(preview);
            encoder.Save(stream);
        }
        if (Environment.GetEnvironmentVariable("MT07_HIL_VALIDATION_PREVIEW") is { } validationPreview &&
            validation.Content is FrameworkElement validationContent)
        {
            validation.Content = null;
            const int width = 1180, height = 840;
            var surface = new System.Windows.Controls.Border { Background = validation.Background, Child = validationContent };
            surface.Measure(new Size(width, height));
            surface.Arrange(new Rect(0, 0, width, height));
            surface.UpdateLayout();
            var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap(width, height, 96, 96,
                System.Windows.Media.PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));
            using var stream = System.IO.File.Create(validationPreview);
            encoder.Save(stream);
        }
        if (Environment.GetEnvironmentVariable("MT07_HIL_STREET_PREVIEW") is { } streetPreview &&
            street.Content is FrameworkElement streetContent)
        {
            street.Content = null;
            const int width = 1080, height = 660;
            var surface = new System.Windows.Controls.Border { Background = street.Background, Child = streetContent };
            surface.Measure(new Size(width, height));
            surface.Arrange(new Rect(0, 0, width, height));
            surface.UpdateLayout();
            var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap(width, height, 96, 96,
                System.Windows.Media.PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));
            using var stream = System.IO.File.Create(streetPreview);
            encoder.Save(stream);
        }
    }

    private static void TestValidation()
    {
        var scenarios = CanScenario.BuiltIns();
        foreach (var scenario in scenarios) scenario.Validate();
        var source = scenarios[1].Steps[1];
        var expected = ExpectedCan.FromBody(source.CommandBody());
        Check(expected.Rpm == 12000 && expected.ValidMask == 0x7fb && expected.Rear == 18012, "Expected raw values");

        var engineBytes = new byte[8];
        BinaryPrimitives.WriteUInt32LittleEndian(engineBytes, 1000);
        BinaryPrimitives.WriteUInt16LittleEndian(engineBytes.AsSpan(4), (ushort)expected.Rpm);
        engineBytes[6] = (byte)expected.Gear;
        engineBytes[7] = 1;
        var vehicleBytes = new byte[20];
        BinaryPrimitives.WriteUInt32LittleEndian(vehicleBytes, 1000);
        BinaryPrimitives.WriteUInt16LittleEndian(vehicleBytes.AsSpan(4), (ushort)expected.ValidMask);
        vehicleBytes[6] = (byte)(expected.EcuGear | expected.Tcs << 3);
        vehicleBytes[7] = (byte)((expected.Pwr - 1) | (expected.DashPwr - 1) << 2 |
            (expected.Starter ? 16 : 0) | (expected.FirstStart ? 32 : 0) | (expected.Neutral ? 128 : 0));
        vehicleBytes[8] = (byte)expected.Pulses;
        vehicleBytes[9] = (byte)expected.Water;
        vehicleBytes[10] = (byte)expected.Air;
        BinaryPrimitives.WriteUInt16LittleEndian(vehicleBytes.AsSpan(11), (ushort)expected.Rear);
        BinaryPrimitives.WriteUInt16LittleEndian(vehicleBytes.AsSpan(13), (ushort)expected.Front);
        BinaryPrimitives.WriteUInt16LittleEndian(vehicleBytes.AsSpan(15), (ushort)expected.Aps);
        BinaryPrimitives.WriteUInt16LittleEndian(vehicleBytes.AsSpan(17), (ushort)expected.Tps);
        vehicleBytes[19] = (byte)expected.Command;
        var engine = (Engine)Protocol.Decode(8, engineBytes)!.Value;
        var vehicle = (Vehicle)Protocol.Decode(12, vehicleBytes)!.Value;
        long now = Stopwatch.GetTimestamp();
        var observation = new Observation(engine, now, vehicle, now);
        var withBrake = observation with { Vehicle = vehicle with { Mask = (ushort)(vehicle.Mask | 0x0800) } };
        Check(TelemetryComparison.Compare(expected, withBrake, now).All(c => c.Passed), "Virtual brake does not affect CAN validation");
        var street = StreetData.FromReceiver(observation, now);
        Check(street.Gear == expected.Gear && street.Rpm == expected.Rpm && street.Speed == expected.Front / 100.0 && street.Power == expected.DashPwr, "Street cockpit reads BLE data");
        Check(StreetData.FromReceiver(observation with { Vehicle = vehicle with { Mask = (ushort)(vehicle.Mask & ~(1 << 9)) } }, now).Speed == expected.Rear / 100.0, "Street cockpit rear speed fallback");
        Check(StreetData.FromReceiver(observation, now + 2 * Stopwatch.Frequency).Speed == null, "Street cockpit hides stale speed");
        Check(TelemetryComparison.Compare(expected, observation, now).All(c => c.Passed), "All CAN checks pass on matching BLE packets");
        Check(TelemetryComparison.Compare(expected, observation with { Engine = engine with { Rpm = 3 } }, now).Any(c => !c.Passed), "Wrong RPM fails");
        Check(TelemetryComparison.Compare(expected, observation with { VehicleTick = now - Stopwatch.Frequency * 2 }, now).Any(c => !c.Passed), "Stale receiver packet fails");
        var dropped = ExpectedCan.FromBody((source with { FrameMask = 510 }).CommandBody());
        var invalid = observation with { Engine = engine with { Valid = false, Gear = 255, Rpm = 0 }, Vehicle = vehicle with { Mask = (ushort)dropped.ValidMask } };
        Check(TelemetryComparison.Compare(dropped, invalid, now).All(c => c.Passed), "Engine timeout checks ignore stale invalid extended values");
        Check(TelemetryComparison.Compare(dropped, observation, now).Any(c => !c.Passed), "Missing timeout fails");
        Check(TelemetryComparison.Compare(dropped, invalid, now, now, now + 1).Any(c => !c.Passed), "Old invalidation fails when a new one is required");
        var baseline = new HilStatus(0, 1, 1, 511, 0, 0, 0, 0, Enumerable.Repeat(new FrameCounts(0, 0, 0), 9).ToArray());
        var after = baseline with { Uptime = 2000, Frames = new uint[] { 200, 20, 2, 200, 40, 40, 40, 20, 4 }.Select(n => new FrameCounts(n, 0, 0)).ToArray() };
        Check(TelemetryComparison.TransmissionChecks(expected, baseline, after).All(c => c.Passed), "Nominal CAN rate checks pass");
        after.Frames[0] = new FrameCounts(8000, 0, 0);
        Check(TelemetryComparison.TransmissionChecks(expected, baseline, after).Any(c => !c.Passed), "CAN flood fails rate check");
        try
        {
            _ = (source with { FrameMask = 507, HoldMs = 1800 }).CommandBody();
            throw new InvalidOperationException("Invalid timeout duration accepted");
        }
        catch (FormatException) { }
    }

    private static void TestRpmSweep()
    {
        var sweep = new RpmSweep();
        long start = Stopwatch.GetTimestamp();
        long half = start + Stopwatch.Frequency / 40;
        sweep.SetTarget(0, start, false);
        sweep.SetTarget(6000, start, true);
        Check(Math.Abs(sweep.ValueAt(half) - 3000) < 1, "Tachometer interpolates halfway between samples");
        Check(Math.Abs(sweep.ValueAt(start + Stopwatch.Frequency / 10) - 6000) < 1, "Tachometer reaches the exact target RPM");
        sweep.SetTarget(12000, half, true);
        Check(Math.Abs(sweep.ValueAt(half) - 3000) < 1, "A new sample starts from the current sweep position");
        sweep.SetTarget(-1, half, true);
        Check(sweep.ValueAt(half) == -1, "Missing RPM clears the sweep immediately");
    }
}
