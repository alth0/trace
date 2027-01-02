using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace Mt07;

public sealed class RideGauges : FrameworkElement
{
    private Lean? lean;
    private Position? position;
    private Engine? engine;
    private Vehicle? vehicle;
    private static readonly Brush White = Brush("#F3F7FA");
    private static readonly Brush Muted = Brush("#9DAFBE");
    private static readonly Brush Cyan = Brush("#77E9D1");
    private static readonly Brush Red = Brush("#FF5265");
    private static readonly Brush RedTrack = Brush("#743743");
    private const int RedlineRpm = 10_500;
    private const int MaxRpm = 12_000;
    private const int SegmentRpm = 250;
    internal static Brush Brush(string hex) => new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex));
    internal void Update(Lean? l, Position? p, Engine? e, Vehicle? v)
    {
        if (l == lean && p == position && e == engine && v == vehicle) return;
        lean = l; position = p; engine = e; vehicle = v;
        InvalidateVisual();
    }
    internal void Reset() => Update(null, null, null, null);
    internal void DrawText(DrawingContext dc, string text, double x, double y, double size, Brush? brush = null, bool bold = false, bool center = false)
    {
        var typeface = new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, bold ? FontWeights.SemiBold : FontWeights.Normal, FontStretches.Normal);
        var formatted = new FormattedText(text, CultureInfo.CurrentCulture, FlowDirection.LeftToRight, typeface, size, brush ?? White, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        dc.DrawText(formatted, new Point(center ? x - formatted.Width / 2 : x, y));
    }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        double w = ActualWidth;
        if (w < 100) return;
        var valid = lean?.Mode is >= 1 and <= 3;
        var speed = SpeedReading.Select(vehicle, position);
        var motor = engine?.Valid == true ? engine : null;
        void Label(string s, double x, double y, double size = 12, Brush? color = null) =>
            DrawText(dc, s, x, y, size, color ?? Muted, true, true);
        Horizon(dc, new Point(w * .24, 84), Math.Min(w * .22, 79),
            valid ? lean!.Roll / 100.0 : null, valid ? lean!.Pitch / 100.0 : null);
        double side = w * .74;
        Label("LEAN ANGLE", side, 7);
        Label(valid ? $"{Math.Abs(lean!.Roll / 100.0):F1}° {(lean.Roll > 0 ? "R" : lean.Roll < 0 ? "L" : "")}" : "—",
            side, 28, Math.Min(w * .109, 46), White);
        Label(valid ? $"Pitch  {lean!.Pitch / 100.0:+0.0;-0.0;0.0}°" : "Pitch  —", side, 91, 17, White);
        Label(lean == null ? "Waiting for attitude" : Protocol.Mode(lean.Mode), side, 126, Math.Min(13, w / 23), Cyan);
        Label(speed.Kmh?.ToString("F0") ?? "—", w * .17, 179, 30, White);
        Label(speed.Source, w * .17, 218);
        Label("km/h", w * .17, 233, 11);
        Label(motor?.Rpm.ToString() ?? "—", w * .53, 179, 30, motor?.Rpm >= RedlineRpm ? Red : White);
        Label("RPM", w * .53, 218);
        string gear = motor?.Gear switch { 0 => "N", >= 1 and <= 6 => motor.Gear.ToString(), 7 => "↔", _ => "—" };
        Label(gear, w * .87, 179, 30, White);
        Label("Gear", w * .87, 218);
        DrawTachometer(dc, w, motor?.Rpm ?? 0);
        Label("Throttle grip", w * .24, 304);
        Label(vehicle?.Has(6) == true ? $"{vehicle.Aps:F0}%" : "—", w * .24, 322, 18, White);
        Label("Inferred braking", w * .74, 304);
        Label(vehicle?.VirtualBrake switch { true => "Active", false => "Off", _ => "—" },
            w * .74, 322, 18, vehicle?.VirtualBrake == true ? Cyan : White);
    }
    private static readonly Brush Track = Brush("#304047");
    private void DrawTachometer(DrawingContext dc, double width, int current)
    {
        // Keep the end labels centered inside the view in compact windows.
        double size = Math.Min(12, width / 26);
        double span = width - 2 * size;
        double step = span * SegmentRpm / MaxRpm;
        double inset = Math.Min(1, step * .12);
        for (int rpm = 0; rpm < MaxRpm; rpm += SegmentRpm)
        {
            double x = size + span * rpm / MaxRpm;
            bool red = rpm >= RedlineRpm;
            bool active = current > rpm || (rpm == RedlineRpm && current == rpm);
            var color = active ? (red ? Red : Cyan) : (red ? RedTrack : Track);
            dc.DrawRoundedRectangle(color, null, new Rect(x + inset, 255, step - 2 * inset, 22), 2, 2);
        }
        for (int rpm = 0; rpm <= MaxRpm; rpm += 1000)
        {
            double x = size + span * rpm / MaxRpm;
            var color = rpm >= RedlineRpm ? Red : Muted;
            DrawText(dc, (rpm / 1000).ToString(), x, 282, size, color, true, true);
        }
    }
    private void Horizon(DrawingContext dc, Point center, double r, double? roll, double? pitch)
    {
        dc.PushClip(new EllipseGeometry(center, r, r));
        dc.DrawEllipse(Brush(roll.HasValue ? "#225775" : "#33404E"), null, center, r, r);
        if (roll.HasValue)
        {
        dc.PushTransform(new RotateTransform(-(roll ?? 0), center.X, center.Y));
        double horizon = center.Y + Math.Clamp(pitch ?? 0, -35, 35) * r / 40;
        dc.DrawRectangle(Brush("#8B6242"), null, new Rect(center.X - 3 * r, horizon, 6 * r, 4 * r));
        dc.DrawLine(new Pen(White, 1.5), new Point(center.X - 3 * r, horizon), new Point(center.X + 3 * r, horizon));
        for (int step = -2; step <= 2; step++)
        {
            if (step == 0) continue;
            double py = horizon + step * r / 3;
            dc.DrawLine(new Pen(White, 1), new Point(center.X - r * .19, py), new Point(center.X + r * .19, py));
        }
        dc.Pop();
        }
        dc.Pop();
        dc.DrawEllipse(null, new Pen(Brush("#647B8A"), 2), center, r, r);
        for (int angle = -60; angle <= 60; angle += 15)
        {
            double a = angle * Math.PI / 180, inner = r * (angle % 30 == 0 ? .87 : .93);
            dc.DrawLine(new Pen(Muted, 1), new Point(center.X + r * Math.Sin(a), center.Y - r * Math.Cos(a)),
                new Point(center.X + inner * Math.Sin(a), center.Y - inner * Math.Cos(a)));
        }
        dc.DrawLine(new Pen(Cyan, 3), new Point(center.X - r * .6, center.Y), new Point(center.X - r * .17, center.Y));
        dc.DrawLine(new Pen(Cyan, 3), new Point(center.X + r * .17, center.Y), new Point(center.X + r * .6, center.Y));
        dc.DrawEllipse(Cyan, null, center, 3, 3);
    }
}
