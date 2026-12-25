using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace Mt07;

public sealed class RideGauges : FrameworkElement
{
    private Lean? lean;
    private Position? position;
    private Engine? engine;
    private Battery? battery;
    private double maxLeft, maxRight;
    private static readonly Brush White = Brush("#F3F7FA");
    private static readonly Brush Muted = Brush("#9DAFBE");
    private static readonly Brush Cyan = Brush("#43D8E9");
    private static readonly Brush Red = Brush("#FF5265");
    private static readonly Brush Green = Brush("#57D99D");
    internal static Brush Brush(string hex) => new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex));
    internal void Update(Lean? l, Position? p, Engine? e, Battery? b)
    {
        lean = l; position = p; engine = e; battery = b;
        if (l != null) { maxLeft = Math.Max(maxLeft, -l.Roll / 100.0); maxRight = Math.Max(maxRight, l.Roll / 100.0); }
        InvalidateVisual();
    }
    internal void Reset() { maxLeft = maxRight = 0; Update(null, null, null, null); }
    internal void DrawText(DrawingContext dc, string text, double x, double y, double size, Brush? brush = null, bool bold = false, bool center = false)
    {
        var typeface = new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, bold ? FontWeights.SemiBold : FontWeights.Normal, FontStretches.Normal);
        var formatted = new FormattedText(text, CultureInfo.CurrentCulture, FlowDirection.LeftToRight, typeface, size, brush ?? White, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        dc.DrawText(formatted, new Point(center ? x - formatted.Width / 2 : x, y));
    }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        double w = ActualWidth, h = ActualHeight;
        if (w < 100 || h < 100) return;
        double pad = 12;
        DrawText(dc, "ENGINE SPEED", pad, 0, 12, Muted, true);
        bool valid = engine?.Valid == true;
        DrawText(dc, (valid ? engine!.Rpm : 0).ToString("N0"), pad, 18, 38, valid && engine!.Rpm >= 10500 ? Red : White, true);
        DrawText(dc, "RPM", pad, 68, 13, Muted);
        string gear = valid ? engine!.Gear switch { 0 => "N", >= 1 and <= 6 => engine.Gear.ToString(), 7 => "↔", _ => "–" } : "–";
        DrawText(dc, "GEAR", w - 47, 0, 12, Muted, true, true);
        DrawText(dc, gear, w - 47, 14, 53, valid && engine!.Gear == 0 ? Green : White, true, true);
        double width = w - 2 * pad, y = 93;
        const int segments = 48;
        double segment = width / segments;
        for (int i = 0; i < segments; i++)
        {
            double rpm = i * 12000.0 / segments;
            bool redline = rpm >= 10500;
            bool active = valid && engine!.Rpm > rpm;
            Brush color = active ? (redline ? Red : Cyan) : Brush(redline ? "#60343D" : "#33404E");
            dc.DrawRoundedRectangle(color, null, new Rect(pad + i * segment, y, Math.Max(1, segment - 2), 20), 2, 2);
        }
        for (int i = 0; i <= 4; i++) DrawText(dc, (i * 3).ToString(), pad + i * width / 4, y + 23, 11, Muted, center: true);
        DrawText(dc, battery?.Valid == true ? $"Battery {battery.Millivolts / 1000.0:F1} V" : "Battery – V", pad, 134, 13, Muted);
        double radius = Math.Max(25, Math.Min((w - 48) / 4, (h - 250) / 2));
        double cy = 162 + radius;
        Point speed = new(w / 4, cy);
        Arc(dc, speed, radius, 250, Brush("#33404E"));
        if (position?.Valid == true)
            Arc(dc, speed, radius, Math.Clamp(position.Kmh / 200, 0, 1) * 250, Cyan);
        DrawText(dc, "GPS SPEED", speed.X, speed.Y - 38, 12, Muted, true, true);
        DrawText(dc, position?.Valid == true ? $"{position.Kmh:F0}" : "–", speed.X, speed.Y - 20, 42, White, true, true);
        DrawText(dc, "km/h", speed.X, speed.Y + 32, 13, Muted, center: true);
        double leanX = w * 3 / 4;
        Horizon(dc, new Point(leanX, cy), radius, lean?.Roll / 100.0, lean?.Pitch / 100.0);
        string rollText = lean == null ? "–" : $"{Math.Abs(lean.Roll / 100.0):F1}° {(lean.Roll > 0 ? "R" : lean.Roll < 0 ? "L" : "")}";
        DrawText(dc, rollText, leanX, cy + radius + 4, 25, White, true, true);
        DrawText(dc, lean == null ? "Pitch –" : $"Pitch {lean.Pitch / 100.0:+0.0;-0.0;0.0}°", leanX, cy + radius + 35, 13, Muted, center: true);
        DrawText(dc, lean == null ? "Waiting for attitude" : Protocol.Mode(lean.Mode), leanX, cy + radius + 55, 13, Cyan, true, true);
        DrawText(dc, $"Max L {maxLeft:F1}°   /   Max R {maxRight:F1}°", speed.X, cy + radius + 12, 12, Muted, center: true);
    }
    private static void Arc(DrawingContext dc, Point center, double r, double sweep, Brush color)
    {
        if (sweep <= 0) return;
        Point P(double a) => new(center.X + r * Math.Cos(a * Math.PI / 180), center.Y + r * Math.Sin(a * Math.PI / 180));
        var geometry = new StreamGeometry();
        using (var context = geometry.Open())
        {
            context.BeginFigure(P(145), false, false);
            context.ArcTo(P(145 + sweep), new Size(r, r), 0, sweep > 180, SweepDirection.Clockwise, true, false);
        }
        dc.DrawGeometry(null, new Pen(color, 7) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round }, geometry);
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
