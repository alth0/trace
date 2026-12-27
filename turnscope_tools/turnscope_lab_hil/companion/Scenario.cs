using System.Globalization;
using System.IO;
using System.Text.Json;

namespace Mt07Hil;

public sealed record ScenarioStep
{
    public string Name { get; init; } = "Operating point";
    public int HoldMs { get; init; } = 1800;
    public int FrameMask { get; init; } = 511;
    public double Rpm { get; init; }
    public int Gear { get; init; }
    public int EcuGear { get; init; }
    public int Tcs { get; init; } = 2;
    public int Pwr { get; init; } = 2;
    public int DashPwr { get; init; } = 2;
    public int RearPulses { get; init; }
    public double RearKmh { get; init; }
    public double FrontKmh { get; init; }
    public double Aps { get; init; }
    public double Tps { get; init; }
    public double CommandedTps { get; init; }
    public double Coolant { get; init; } = 20;
    public double Air { get; init; } = 20;
    public bool Starter { get; init; }
    public bool FirstStart { get; init; }
    public int NeutralCode { get; init; } = 0x60;

    internal string CommandBody()
    {
        if (string.IsNullOrWhiteSpace(Name) || HoldMs < 1500 || HoldMs > 60000 ||
            FrameMask is < 1 or > 511 || Gear is < 0 or > 7 || EcuGear is < 0 or > 7 ||
            Tcs is < 0 or > 2 || Pwr is < 1 or > 2 || DashPwr is < 1 or > 2 || NeutralCode is not (0 or 96 or 112))
            throw new FormatException($"Invalid timing, mask or signal value in {Name}.");
        int minimumHold = (FrameMask & 4) == 0 ? 4200 : (FrameMask & 256) == 0 ? 2700 : 1500;
        if (HoldMs < minimumHold) throw new FormatException($"{Name}: hold at least {minimumHold} ms for timeout validation.");
        var m = new HilModel();
        void Set(NumericParameter parameter, double value)
        {
            if (!double.IsFinite(value) || value < parameter.Minimum || value > parameter.Maximum)
                throw new FormatException($"{Name}: {parameter.Label} is outside its supported range.");
            parameter.Value = value;
        }
        Set(m.Rpm, Rpm); Set(m.Pulses, RearPulses);
        Set(m.RearSpeed, RearKmh); Set(m.FrontSpeed, FrontKmh);
        Set(m.Aps, Aps); Set(m.Tps, Tps); Set(m.Commanded, CommandedTps);
        Set(m.Coolant, Coolant); Set(m.Air, Air);
        for (int i = 0; i < m.Frames.Length; i++) m.Frames[i].Enabled = (FrameMask & (1 << i)) != 0;
        return m.CommandBody(true, Gear, EcuGear, Tcs, Pwr, DashPwr, Starter, FirstStart, NeutralCode);
    }
}

public sealed record CanScenario(string Name, ScenarioStep[] Steps)
{
    public override string ToString() => Name;
    internal static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    internal void Validate()
    {
        if (string.IsNullOrWhiteSpace(Name) || Steps == null || Steps.Length is < 1 or > 200)
            throw new FormatException("A scenario needs a name and 1–200 steps.");
        if (Steps[0] == null || Steps[0].FrameMask != 511)
            throw new FormatException("The first step must enable every CAN ID to establish a fresh baseline.");
        foreach (var step in Steps)
        {
            if (step == null) throw new FormatException("Scenario contains an empty step.");
            _ = step.CommandBody();
        }
    }
    internal static CanScenario Read(string path)
    {
        var result = JsonSerializer.Deserialize<CanScenario>(File.ReadAllText(path), JsonOptions)
            ?? throw new FormatException("Empty scenario.");
        result.Validate();
        return result;
    }
    internal void Write(string path) => File.WriteAllText(path, JsonSerializer.Serialize(this, JsonOptions));

    // Illustrative operating points; the ratios and circumference are intentional
    // scenario parameters, rather than a calibrated motorcycle powertrain model.
    private static ScenarioStep Ride(string name, double kmh, int gear, double grip)
    {
        double[] ratios = [0, 14, 10, 7.6, 6.4, 5.6, 5.0];
        const double circumference = 1.98;
        double wheelRps = kmh / 3.6 / circumference;
        return new ScenarioStep
        {
            Name = name, Gear = gear, EcuGear = gear, Rpm = Math.Max(1300, wheelRps * 60 * ratios[gear]),
            RearKmh = kmh, FrontKmh = kmh, RearPulses = (int)Math.Round(wheelRps * 46 / 100),
            Aps = grip, Tps = grip * .85, CommandedTps = grip * .85,
            FirstStart = true, NeutralCode = 0, Coolant = 85, Air = 24,
        };
    }

    internal static CanScenario[] BuiltIns()
    {
        var idle = new ScenarioStep { Name = "Idle in neutral", Rpm = 1300, FirstStart = true, Coolant = 80, Air = 24 };
        var cruise = Ride("Cruise in third", 65, 3, 32);
        return
        [
            new("Ride and CAN dropout regression",
            [
                new() { Name = "Key on, engine off", Coolant = 25, Air = 24 },
                new() { Name = "Starter signal", Rpm = 250, Starter = true, Coolant = 25, Air = 24 },
                idle,
                Ride("Launch in first", 24, 1, 60),
                Ride("Accelerate in second", 45, 2, 75),
                cruise with { Name = "Cruise / ride modes", Tcs = 1, Pwr = 1, DashPwr = 2 },
                Ride("Decelerate and downshift", 32, 2, 0),
                cruise with { Name = "Between gears", Gear = 7, EcuGear = 3 },
                cruise with { Name = "Drop engine ID 0x27C", FrameMask = 510 },
                cruise with { Name = "Recover engine ID" },
                cruise with { Name = "Drop rear/front speed and throttle", FrameMask = 511 & ~(16 | 32 | 64 | 128) },
                cruise with { Name = "Recover wheel speeds and throttle" },
                cruise with { Name = "Drop temperatures and dash PWR", FrameMask = 511 & ~(4 | 256), HoldMs = 4500 },
                cruise with { Name = "Recover slow CAN IDs" },
                cruise with { Name = "Drop neutral", FrameMask = 511 & ~8 },
                idle with { Name = "Return to idle and restore all IDs" },
            ]),
            new("Signal extremes and validity",
            [
                new() { Name = "Baseline" },
                new() { Name = "High encoded values", Rpm = 12000, Gear = 6, EcuGear = 6, Tcs = 2,
                    Pwr = 2, DashPwr = 2, RearPulses = 255, RearKmh = 180.12, FrontKmh = 179.85,
                    Aps = 100, Tps = 100, CommandedTps = 100, Coolant = 129.375, Air = -30,
                    Starter = true, FirstStart = true, NeutralCode = 0 },
                new() { Name = "Different ECU gear, PWR and wheel speeds", Rpm = 4500, Gear = 7, EcuGear = 2,
                    Pwr = 1, DashPwr = 2, RearKmh = 81.23, FrontKmh = 65.43, Aps = 25, Tps = 50,
                    CommandedTps = 75, Tcs = 0, NeutralCode = 112, FirstStart = true },
                new() { Name = "Zero values / neutral", Pwr = 1, DashPwr = 1, Tcs = 0, Coolant = -30, Air = -30 },
            ]),
        ];
    }
}

internal sealed record ExpectedCan(bool Running, int FrameMask, int Rpm, int Gear, int EcuGear,
    int Tcs, int Pwr, int Pulses, bool Starter, bool FirstStart, int Water, int Air,
    bool Neutral, int Rear, int Front, int Aps, int Tps, int Command, int DashPwr)
{
    // Read the exact transmitted wire integers, including all quantization.
    public static ExpectedCan FromBody(string body)
    {
        string[] fields = body.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        int N(int index) => int.Parse(fields[index], CultureInfo.InvariantCulture);
        return new(N(0) != 0, N(1), (N(2) * 100 + 128) / 256, N(3), N(4), N(5), N(6), N(7),
            N(8) != 0, N(9) != 0, N(11), N(12), N(13) != 0,
            N(14), N(15), N(16), N(17), N(18), N(19));
    }
    public bool Enabled(int index) => Running && (FrameMask & (1 << index)) != 0;
    public int ValidMask => (Enabled(0) ? 3 : 0) | (Enabled(2) ? 8 : 0) |
        (Enabled(3) ? 16 : 0) | (Enabled(4) ? 32 : 0) | (Enabled(5) ? 192 : 0) |
        (Enabled(6) ? 256 : 0) | (Enabled(7) ? 512 : 0) | (Enabled(8) ? 1024 : 0);
}
