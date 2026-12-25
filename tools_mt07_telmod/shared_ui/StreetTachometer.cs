using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace Mt07.Dashboard;

public sealed class StreetTachometer : FrameworkElement
{
    private const int Segments = 48;
    private const double Maximum = 12000;
    private const double Redline = 10500;
    private const double LeftInset = 9;
    private DrawingGroup? background;
    private DrawingGroup? illuminated;
    private Size cachedSize;
    private double cachedDpi;
    public static readonly DependencyProperty RpmProperty = DependencyProperty.Register(nameof(Rpm), typeof(double),
        typeof(StreetTachometer), new FrameworkPropertyMetadata(-1.0, FrameworkPropertyMetadataOptions.AffectsRender));

    public double Rpm { get => (double)GetValue(RpmProperty); set => SetValue(RpmProperty, value); }

    private static readonly Brush Active = Brush("#53E4D9");
    private static readonly Brush Inactive = Brush("#28404D");
    private static readonly Brush RedActive = Brush("#FF5D62");
    private static readonly Brush RedInactive = Brush("#65333D");
    private static readonly Brush Text = Brush("#CEE2E8");
    private static readonly Brush RedText = Brush("#FF868A");

    private static Brush Brush(string color)
    {
        var brush = new SolidColorBrush((Color)ColorConverter.ConvertFromString(color));
        brush.Freeze();
        return brush;
    }

    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        double width = ActualWidth - 24;
        if (width <= 0 || ActualHeight < 60) return;
        double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
        if (background == null || illuminated == null || cachedSize != RenderSize || cachedDpi != dpi)
            BuildLayers(width, dpi);
        dc.DrawDrawing(background!);
        if (Rpm <= 0) return;

        // A continuous clip across the cached active segments provides partial
        // segment fill, including movement smaller than one 250-rpm segment.
        double fraction = Math.Clamp(Rpm / Maximum, 0, 1);
        dc.PushClip(new RectangleGeometry(new Rect(0, 0, LeftInset + (width + 2) * fraction, ActualHeight)));
        dc.DrawDrawing(illuminated!);
        dc.Pop();
    }

    private void BuildLayers(double width, double dpi)
    {
        cachedSize = RenderSize;
        cachedDpi = dpi;
        background = new DrawingGroup();
        illuminated = new DrawingGroup();
        double step = width / Segments;
        double baseY = ActualHeight - 8;
        double LabelY(double fraction) => baseY - 42 - Math.Min(fraction / .25, 1) * 21 - 20;

        using (var inactiveLayer = background.Open())
        using (var activeLayer = illuminated.Open())
        {
            for (int i = 0; i < Segments; i++)
            {
                double fraction = i / (double)Segments;
                double x = LeftInset + i * step;
                double top = baseY - 42 - Math.Min(fraction / .25, 1) * 21;
                bool red = i * (Maximum / Segments) >= Redline;
                var geometry = new StreamGeometry();
                using (var context = geometry.Open())
                {
                    context.BeginFigure(new Point(x + 5, top), true, true);
                    context.LineTo(new Point(x + step + 2, top), true, false);
                    context.LineTo(new Point(x + step - 3, baseY), true, false);
                    context.LineTo(new Point(x, baseY), true, false);
                }
                geometry.Freeze();
                inactiveLayer.DrawGeometry(red ? RedInactive : Inactive, null, geometry);
                activeLayer.DrawGeometry(red ? RedActive : Active, null, geometry);
            }

            var typeface = new Typeface(new FontFamily("Bahnschrift"), FontStyles.Normal, FontWeights.Medium, FontStretches.Normal);
            for (int i = 0; i <= 12; i++)
            {
                double fraction = i / 12.0;
                var label = new FormattedText(i.ToString(CultureInfo.InvariantCulture), CultureInfo.InvariantCulture,
                    FlowDirection.LeftToRight, typeface, 15, i >= 11 ? RedText : Text, dpi);
                double x = Math.Clamp(LeftInset + fraction * width - label.Width / 2, 0, ActualWidth - label.Width);
                inactiveLayer.DrawText(label, new Point(x, LabelY(fraction)));
            }
        }
        background.Freeze();
        illuminated.Freeze();
    }
}
