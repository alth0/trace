using System.ComponentModel;
using System.Globalization;
using System.Runtime.CompilerServices;

namespace Mt07Hil;

public abstract class Observable : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;
    protected void Changed([CallerMemberName] string? name = null) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

public sealed class NumericParameter(string label, double minimum, double maximum, double step, double initial) : Observable
{
    private readonly double defaultValue = initial;
    private double value = initial;
    public string Label { get; } = label;
    public double Minimum { get; } = minimum;
    public double Maximum { get; } = maximum;
    public double Step { get; } = step;
    public double Value
    {
        get => value;
        set
        {
            if (!double.IsFinite(value)) return;
            double next = Math.Clamp(value, Minimum, Maximum);
            if (next == this.value)
            {
                if (next != value) Changed();
                return;
            }
            this.value = next;
            Changed();
        }
    }
    public void Reset() => Value = defaultValue;
}

public sealed class FrameRow(string id, int hz, int minDlc, int dlc, string template) : Observable
{
    private readonly int defaultDlc = dlc;
    private readonly string defaultTemplate = template;
    private bool enabled = true;
    private int length = dlc;
    private string baseBytes = template;
    private string measured = "–";
    private string dropped = "0";
    public string Id { get; } = id;
    public int Hz { get; } = hz;
    public int MinDlc { get; } = minDlc;
    public bool Enabled { get => enabled; set { enabled = value; Changed(); } }
    public int Dlc { get => length; set { length = value; Changed(); } }
    public string Template { get => baseBytes; set { baseBytes = value; Changed(); } }
    public string Measured { get => measured; set { measured = value; Changed(); } }
    public string Dropped { get => dropped; set { dropped = value; Changed(); } }
    public string Encode()
    {
        string hex = string.Concat(Template.Where(c => !char.IsWhiteSpace(c) && c != '-'));
        if (Dlc < MinDlc || Dlc > 8) throw new FormatException($"{Id}: DLC must be {MinDlc}–8.");
        if (hex.Length != 16 || hex.Any(c => !Uri.IsHexDigit(c)))
            throw new FormatException($"{Id}: template must contain exactly eight hexadecimal bytes.");
        return $"{Dlc}:{hex.ToUpperInvariant()}";
    }
    public void Reset() { Enabled = true; Dlc = defaultDlc; Template = defaultTemplate; }
}

public sealed class HilModel
{
    public NumericParameter Rpm { get; } = new("Engine RPM", 0, 25599.6, 50, 0);
    public NumericParameter Pulses { get; } = new("Rear pulses / 10 ms", 0, 255, 1, 0);
    public NumericParameter FrontSpeed { get; } = new("Front speed (km/h)", 0, 655.35, 1, 0);
    public NumericParameter RearSpeed { get; } = new("Rear speed (km/h)", 0, 655.35, 1, 0);
    public NumericParameter Aps { get; } = new("Throttle grip (%)", 0, 100, 1, 0);
    public NumericParameter Tps { get; } = new("Throttle valve (%)", 0, 100, 1, 0);
    public NumericParameter Commanded { get; } = new("Commanded valve (%)", 0, 100, 1, 0);
    public NumericParameter Coolant { get; } = new("Coolant (°C)", -30, 129.375, .625, 20);
    public NumericParameter Air { get; } = new("Air (°C)", -30, 129.375, .625, 20);

    public NumericParameter[] EngineParameters => [Rpm, Pulses];
    public NumericParameter[] MotionParameters => [FrontSpeed, RearSpeed];
    public NumericParameter[] ThrottleParameters => [Aps, Tps, Commanded];
    public NumericParameter[] TemperatureParameters => [Coolant, Air];
    public FrameRow[] Frames { get; } =
    [
        new("27C", 100, 7, 7, "00 00 00 04 40 00 30 00"),
        new("383", 10, 5, 8, "00 00 00 00 00 00 00 00"),
        new("512", 1, 2, 8, "00 00 00 00 00 00 00 00"),
        new("751", 100, 7, 8, "80 00 04 02 40 00 60 00"),
        new("756", 20, 4, 8, "00 00 00 00 00 00 00 00"),
        new("758", 20, 8, 8, "00 00 00 00 00 00 00 00"),
        new("759", 20, 3, 8, "00 00 00 00 00 00 00 00"),
        new("765", 10, 7, 8, "00 00 00 00 00 00 00 00"),
        new("76E", 2, 2, 8, "00 00 00 00 00 00 00 00")
    ];

    public int TargetRate => Frames.Where(frame => frame.Enabled).Sum(frame => frame.Hz);
    private static int Quantize(double value, double scale, int max) =>
        (int)Math.Clamp(Math.Round(value * scale, MidpointRounding.AwayFromZero), 0, max);
    private static int Bit(bool value) => value ? 1 : 0;

    /** The serial command sends the wire integers to the firmware, never locale-dependent floats. */
    public string CommandBody(bool run, int gear, int ecuGear, int tcs, int pwr, int dashPwr,
        bool starter, bool firstStart, int neutral)
    {
        if (tcs is < 0 or > 2 || pwr is < 1 or > 2 || dashPwr is < 1 or > 2)
            throw new FormatException("TCS must be 0–2 and both PWR values must be 1–2.");
        int mask = 0;
        for (int i = 0; i < Frames.Length; i++)
            if (Frames[i].Enabled) mask |= 1 << i;
        var fields = new int[]
        {
            Bit(run), mask, Quantize(Rpm.Value, 256.0 / 100, 65535), gear, ecuGear,
            tcs, pwr, Quantize(Pulses.Value, 1, 255),
            Bit(starter), Bit(firstStart), 0,
            Quantize(Coolant.Value + 30, 1 / .625, 255), Quantize(Air.Value + 30, 1 / .625, 255),
            neutral, Quantize(RearSpeed.Value, 100, 65535), Quantize(FrontSpeed.Value, 100, 65535),
            Quantize(Aps.Value, 31672.0 / 100, 65535), Quantize(Tps.Value, 2310.4 / 100, 4095),
            Quantize(Commanded.Value, 144.4 / 100, 255), dashPwr
        };
        return string.Join(" ", fields.Select(value => value.ToString(CultureInfo.InvariantCulture))
            .Concat(Frames.Select(frame => frame.Encode())));
    }

    public void Reset()
    {
        foreach (var parameter in EngineParameters.Concat(MotionParameters).Concat(ThrottleParameters).Concat(TemperatureParameters))
            parameter.Reset();
        foreach (var frame in Frames) frame.Reset();
    }
}
