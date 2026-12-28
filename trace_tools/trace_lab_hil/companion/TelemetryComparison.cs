using System.Diagnostics;
using System.Globalization;
using Mt07;

namespace Mt07Hil;

internal sealed record Observation(Engine? Engine, long EngineTick, Vehicle? Vehicle, long VehicleTick)
{
    public static Observation Empty { get; } = new(null, 0, null, 0);
}

public sealed record ValidationCheck(string Signal, string Expected, string Received, string Result)
{
    public bool Passed => Result == "PASS";
}

internal static class TelemetryComparison
{
    private static readonly FrameRow[] FrameDefinitions = new HilModel().Frames;
    private static string Number(double value) => value.ToString("0.###", CultureInfo.InvariantCulture);
    private static string Gear(int value) => value switch { 0 => "N", 7 => "Between", 255 => "–", _ => value.ToString(CultureInfo.InvariantCulture) };
    private static string Flag(int value) => value == 0 ? "Off" : "On";
    private static string Integer(int value) => value.ToString(CultureInfo.InvariantCulture);
    private static bool Recent(long tick, long now) => tick != 0 && Stopwatch.GetElapsedTime(tick, now).TotalMilliseconds < 1000;

    // Standard Classic CAN frame plus intermission, before variable bit stuffing.
    public static double MinimumBusLoad(string body, uint bitrateKbps)
    {
        if (bitrateKbps == 0) return 0;
        var expected = ExpectedCan.FromBody(body);
        var fields = body.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        double bitsPerSecond = 0;
        for (int i = 0; i < FrameDefinitions.Length; i++)
            if (expected.Enabled(i)) bitsPerSecond += FrameDefinitions[i].Hz * (47 + 8 * (fields[20 + i][0] - '0'));
        return bitsPerSecond / (bitrateKbps * 1000) * 100;
    }

    public static List<ValidationCheck> Compare(ExpectedCan e, Observation o, long now,
        long vehicleMinimumTick = 0, long engineMinimumTick = 0)
    {
        var checks = new List<ValidationCheck>();
        var engine = o.Engine;
        var vehicle = o.Vehicle;
        bool engineAvailable = engine != null && o.EngineTick >= engineMinimumTick &&
            (!e.Enabled(0) && !engine.Valid || Recent(o.EngineTick, now));
        bool vehicleAvailable = vehicle != null && o.VehicleTick >= vehicleMinimumTick &&
            (e.ValidMask == 0 && vehicle.Mask == 0 || Recent(o.VehicleTick, now));

        void Check(string name, bool enabled, int expected, bool available, bool valid, int actual, Func<int, string> format)
        {
            string wanted = enabled ? format(expected) : "Timed out";
            string got = !available ? "No fresh packet" : valid ? format(actual) : "Timed out";
            checks.Add(new(name, wanted, got, available && enabled == valid && (!enabled || expected == actual) ? "PASS" : "FAIL"));
        }

        // The legacy engine packet deliberately clears RPM and uses 0xFF for
        // gear at timeout. Compare the invalid payload too, not only Valid.
        bool engineValid = e.Enabled(0);
        checks.Add(new("Engine packet validity", engineValid ? "Valid" : "Timed out",
            !engineAvailable ? "No fresh packet" : engine!.Valid ? "Valid" : "Timed out",
            engineAvailable && engine!.Valid == engineValid ? "PASS" : "FAIL"));
        void EngineField(string name, int expected, int actual, Func<int, string> format)
        {
            checks.Add(new(name, format(expected), engineAvailable ? format(actual) : "No fresh packet",
                engineAvailable && actual == expected ? "PASS" : "FAIL"));
        }
        EngineField("RPM", engineValid ? e.Rpm : 0, engine?.Rpm ?? -1, Integer);
        EngineField("Gear", engineValid ? e.Gear : 255, engine?.Gear ?? 255, Gear);

        // The estimator-derived brake is independent of the CAN traffic on the HiL bench.
        int canValidity = vehicleAvailable ? vehicle!.Mask & ~0x0800 : 0;
        checks.Add(new("CAN validity mask", $"0x{e.ValidMask:X3}", vehicleAvailable ? $"0x{canValidity:X3}" : "No fresh packet",
            vehicleAvailable && canValidity == e.ValidMask ? "PASS" : "FAIL"));
        void Field(string name, int bit, int expected, int actual, Func<int, string> format) =>
            Check(name, (e.ValidMask & (1 << bit)) != 0, expected, vehicleAvailable, vehicle?.Has(bit) == true, actual, format);
        Field("ECU gear", 0, e.EcuGear, vehicle?.EcuGear ?? 0, Gear);
        Field("TCS", 0, e.Tcs, vehicle?.Tcs ?? 0, Integer);
        Field("PWR", 0, e.Pwr, vehicle?.Pwr ?? 0, Integer);
        Field("Rear pulses / 10 ms", 0, e.Pulses, vehicle?.RearPulses ?? 0, Integer);
        Field("Starter", 0, e.Starter ? 1 : 0, vehicle?.Starter == true ? 1 : 0, Flag);
        Field("First start", 1, e.FirstStart ? 1 : 0, vehicle?.FirstStart == true ? 1 : 0, Flag);
        Field("Coolant (°C)", 3, e.Water, vehicle?.WaterRaw ?? 0, v => Number(v * .625 - 30));
        Field("Air (°C)", 3, e.Air, vehicle?.AirRaw ?? 0, v => Number(v * .625 - 30));
        Field("Neutral switch", 4, e.Neutral ? 1 : 0, vehicle?.Neutral == true ? 1 : 0, Flag);
        Field("Rear speed (km/h)", 5, e.Rear, vehicle?.RearRaw ?? 0, v => Number(v / 100.0));
        Field("Throttle grip (%)", 6, e.Aps, vehicle?.ApsRaw ?? 0, v => Number(v * 100.0 / 31672));
        Field("Throttle valve (%)", 7, e.Tps, vehicle?.TpsRaw ?? 0, v => Number(v * 100.0 / 2310.4));
        Field("Commanded valve (%)", 8, e.Command, vehicle?.CommandRaw ?? 0, v => Number(v * 100.0 / 144.4));
        Field("Front speed (km/h)", 9, e.Front, vehicle?.FrontRaw ?? 0, v => Number(v / 100.0));
        Field("Dash PWR", 10, e.DashPwr, vehicle?.PwrDash ?? 0, Integer);
        return checks;
    }

    public static IEnumerable<ValidationCheck> TransmissionChecks(ExpectedCan expected, HilStatus first, HilStatus last)
    {
        double seconds = unchecked(last.Uptime - first.Uptime) / 1000.0;
        for (int i = 0; i < FrameDefinitions.Length; i++)
        {
            var definition = FrameDefinitions[i];
            var before = first.Frames[i];
            var after = last.Frames[i];
            uint sent = unchecked(after.Sent - before.Sent);
            uint failures = unchecked(after.Failed - before.Failed);
            uint skipped = unchecked(after.Skipped - before.Skipped);
            bool enabled = expected.Enabled(i);
            double target = definition.Hz * seconds;
            bool countOk = enabled ? seconds > 0 && sent > 0 && Math.Abs(sent - target) <= Math.Max(1.0, target * .05) : sent == 0;
            bool pass = countOk && failures == 0 && skipped == 0;
            yield return new($"TX 0x{definition.Id}", enabled ? $"{definition.Hz} Hz, no drops" : "0 frames",
                $"{(seconds > 0 ? sent / seconds : 0):0.0} Hz / {failures} failed / {skipped} skipped", pass ? "PASS" : "FAIL");
        }
        uint errors = unchecked(last.BusErrors - first.BusErrors);
        yield return new("CAN bus errors", "0 new / active", $"{errors} new / state {last.BusState}", errors == 0 && last.BusState == 0 ? "PASS" : "FAIL");
    }
}

public sealed record StepResult(string Name, int FrameMask, double ElapsedMs, ValidationCheck[] Checks)
{
    public bool Passed => Checks.Length > 0 && Checks.All(check => check.Passed);
}

public sealed record ValidationReport(string Scenario, DateTimeOffset Started, DateTimeOffset Finished,
    string Result, string Detail, uint Bitrate, bool NoAck, StepResult[] Steps);
