using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace Mt07;

public sealed class VehicleGauges : FrameworkElement
{
    private Vehicle? vehicle;
    private Engine? engine;
    private double? decel;
    private readonly DecelerationWindow deceleration = new();
    private static readonly Brush White = RideGauges.Brush("#F3F7FA");
    private static readonly Brush Muted = RideGauges.Brush("#9DAFBE");
    private static readonly Brush Cyan = RideGauges.Brush("#43D8E9");
    private static readonly Brush Green = RideGauges.Brush("#57D99D");
    private static readonly Brush Red = RideGauges.Brush("#FF5265");
    private static readonly Brush Track = RideGauges.Brush("#33404E");

    internal void Update(Vehicle? value, Engine? engineReading) => Update(value, engineReading, deceleration.Update(value));

    internal void Update(Vehicle? value, Engine? engineReading, double? decelReading)
    {
        vehicle = value; engine = engineReading; decel = decelReading;
        InvalidateVisual();
    }

    internal double? DecelReading => decel;

    private bool Has(int signal) => vehicle?.Has(signal) == true;
    private string Value(int signal, double value, string format) => Has(signal) ? value.ToString(format, CultureInfo.CurrentCulture) : "–";
    private void Text(DrawingContext dc, string value, double x, double y, double size, Brush color, bool bold = false, TextAlignment alignment = TextAlignment.Left)
    {
        var typeface = new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, bold ? FontWeights.SemiBold : FontWeights.Normal, FontStretches.Normal);
        var formatted = new FormattedText(value, CultureInfo.CurrentCulture, FlowDirection.LeftToRight, typeface, size, color, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        double origin = alignment switch { TextAlignment.Center => x - formatted.Width / 2, TextAlignment.Right => x - formatted.Width, _ => x };
        dc.DrawText(formatted, new Point(origin, y));
    }
    private void Metric(DrawingContext dc, string title, string value, double x, double y, Brush color)
    {
        Text(dc, title, x, y, 11, Muted, alignment: TextAlignment.Center);
        Text(dc, value, x, y + 15, 24, color, true, TextAlignment.Center);
    }
    private void Bar(DrawingContext dc, string title, double value, bool valid, double y, double w, Brush color)
    {
        Text(dc, title, 0, y, 12, Muted);
        Text(dc, valid ? $"{value:F1}%" : "–", w, y, 13, White, true, TextAlignment.Right);
        dc.DrawRoundedRectangle(Track, null, new Rect(0, y + 21, w, 9), 4, 4);
        if (valid)
            dc.DrawRoundedRectangle(color, null, new Rect(0, y + 21, Math.Clamp(value / 100, 0, 1) * w, 9), 4, 4);
    }
    private void DecelMeter(DrawingContext dc, double x)
    {
        Text(dc, vehicle?.VirtualBrake == true ? "BRAKE" : "DECEL", x, 0, 11, Muted, alignment: TextAlignment.Center);
        for (int i = 0; i < 12; i++)
            dc.DrawRoundedRectangle(decel >= i + 0.5 ? Cyan : Track, null,
                new Rect(x - 24, 64 - 4 * i, 12, 3), 1, 1);
        Text(dc, decel.HasValue ? $"{decel.Value:F1}" : "–", x - 5, 28, 16, White, true);
        Text(dc, "m/s²", x - 5, 47, 10, Muted);
    }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        double w = ActualWidth;
        if (w < 100) return;
        Vehicle v = vehicle ?? new Vehicle(0,0,0,0,0,0,0,0,0,0,0,0);
        string ecu = Has(0) ? v.EcuGear switch { 0 => "N", 7 => "↔", _ => v.EcuGear.ToString() } : "–";
        Metric(dc, "ECU GEAR", ecu, w / 8, 0, White);
        Metric(dc, "TCS", Value(0, v.Tcs, "0"), 3 * w / 8, 0, White);
        Metric(dc, "PWR", Has(0) ? v.Pwr.ToString() : Value(10, v.PwrDash, "0"), 5 * w / 8, 0, White);
        DecelMeter(dc, 7 * w / 8);
        Metric(dc, "FRONT km/h", Value(9, v.FrontKmh, "F1"), w / 4, 78, Cyan);
        Metric(dc, "REAR km/h", Value(5, v.RearKmh, "F1"), 3 * w / 4, 78, Cyan);
        Bar(dc, "THROTTLE GRIP", v.Aps, Has(6), 132, w, Cyan);
        Bar(dc, "THROTTLE VALVE", v.Tps, Has(7), 172, w, Green);
        Bar(dc, "COMMANDED VALVE", v.CommandedTps, Has(8), 212, w, Cyan);
        Metric(dc, "COOLANT °C", Value(3, v.Water, "F1"), w / 6, 259, White);
        Metric(dc, "AIR °C", Value(3, v.Air, "F1"), w / 2, 259, White);
        Metric(dc, "REAR PULSES", Value(0, v.RearPulses, "0"), 5 * w / 6, 259, White);
        string starter = Has(0) ? v.Starter ? "active" : "idle" : "–";
        string first = Has(1) ? v.FirstStart ? "yes" : "no" : "–";
        Text(dc, $"Starter: {starter}  ·  First start: {first}", 0, 311, 12, Muted);
        string neutral = engine?.Valid == true && engine.Rpm == 0 && Has(4) ? v.Neutral ? "N" : "in gear" : "–";
        Text(dc, $"Neutral switch: {neutral}  ·  PWR dash: {Value(10, v.PwrDash, "0")}", 0, 331, 12, Muted);
    }
}
