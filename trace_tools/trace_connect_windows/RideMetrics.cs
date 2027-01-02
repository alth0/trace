namespace Mt07;

// Wire timestamps wrap at 2^32 ms. Use only short signed differences.
internal readonly record struct SpeedReading(double? Kmh, string Source)
{
    public static SpeedReading Select(Vehicle? v, Position? p) =>
        v?.Has(9) == true ? new(v.FrontKmh, "Front wheel") :
        v?.Has(5) == true ? new(v.RearKmh, "Rear wheel") :
        p?.Valid == true ? new(p.Kmh, "GNSS") : new(null, "Speed");
}

internal sealed class RideMetrics
{
    private Position? previous;
    private uint? wheelTime;
    private double? left, right, pitch, peak, distance;
    private static double Max(double? last, double value) => Math.Max(last ?? 0, value);

    public void Observe(object sample)
    {
        switch (sample)
        {
            case Lean { Mode: >= 1 and <= 3 } l:
                left = Max(left, -l.Roll / 100.0);
                right = Max(right, l.Roll / 100.0);
                pitch = Max(pitch, Math.Abs(l.Pitch / 100.0));
                break;
            case Vehicle v:
                var speed = SpeedReading.Select(v, null).Kmh;
                wheelTime = speed.HasValue ? v.Time : null;
                if (speed.HasValue) peak = Max(peak, speed.Value);
                break;
            case Position p:
                if (!p.Valid) { previous = null; break; }
                if (wheelTime == null || unchecked((int)(p.Time - wheelTime.Value)) > 1000)
                    peak = Max(peak, p.Kmh);
                if (previous != null)
                {
                    int dt = unchecked((int)(p.Time - previous.Time));
                    if (dt <= 0) break;
                    if (dt <= 2000)
                        distance = (distance ?? 0) + (p.Kmh + previous.Kmh) * dt / 7200000;
                }
                previous = p;
                break;
        }
    }

    private static string Value(double? v, string units) => v.HasValue ? $"{v:F1}{units}" : "—";
    public string Summary => $"Lean  {Value(left, "°")} L  /  {Value(right, "°")} R     ·     Peak |pitch|  {Value(pitch, "°")}\n" +
        $"Max speed  {Value(peak, " km/h")}     ·     GNSS distance  {Value(distance, " km")}";
}
