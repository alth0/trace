using System.Windows;
using System.Windows.Media;

namespace Mt07;

public sealed class RideHistory : FrameworkElement
{
    private readonly (double? Speed, double? Lean)[] samples = new (double?, double?)[640];
    private DrawingGroup? traces;
    private double renderedWidth;
    private double duration = 1, cursor, peak = 1;
    private readonly Pen speed = new(RideGauges.Brush("#77E9D1"), 1.5);
    private readonly Pen lean = new(RideGauges.Brush("#82ACFF"), 1.5);
    internal void Load(ReplayLog log)
    {
        duration = Math.Max(1, log.Duration);
        for (int i = 0; i < samples.Length; i++)
        {
            var frame = log.Frame((long)(duration * i / (samples.Length - 1)));
            double? kmh = SpeedReading.Select(frame.Vehicle, frame.Position).Kmh;
            peak = Math.Max(peak, kmh ?? 0);
            samples[i] = (kmh, frame.Lean?.Mode is >= 1 and <= 3 ? frame.Lean.Roll / 100.0 : null);
        }
    }

    internal long CursorTime { set { cursor = value / duration; InvalidateVisual(); } }
    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        if (traces == null || w != renderedWidth)
        {
            renderedWidth = w;
            traces = new DrawingGroup();
            using (var context = traces.Open()) DrawTraces(context, w);
            traces.Freeze();
        }
        dc.DrawDrawing(traces);
        dc.DrawLine(new Pen(Brushes.White, 1), new Point(cursor * w, 1), new Point(cursor * w, 49));
    }

    private void DrawTraces(DrawingContext dc, double w)
    {
        Point? a = null, b = null;
        for (int i = 0; i < samples.Length; i++)
        {
            double x = w * i / (samples.Length - 1);
            Point? p = samples[i].Speed is double s ? new Point(x, 47 - 44 * s / peak) : null;
            Point? q = samples[i].Lean is double l ? new Point(x, 25 - 22 * Math.Clamp(l / 60, -1, 1)) : null;
            if (a.HasValue && p.HasValue) dc.DrawLine(speed, a.Value, p.Value);
            if (b.HasValue && q.HasValue) dc.DrawLine(lean, b.Value, q.Value);
            a = p; b = q;
        }
    }
}
