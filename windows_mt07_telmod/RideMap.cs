using System.IO;
using System.Net.Http;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace Mt07;

public sealed class RideMap : FrameworkElement
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(10) };
    private readonly Dictionary<(int Z, int X, int Y), BitmapSource?> tiles = [];
    private readonly Queue<(int Z, int X, int Y)> requests = [];
    private readonly List<Position> route = [];
    private Position? current;
    private double latitude, longitude;
    private int zoom = 16;
    private bool centered, online, fetching, follow = true;
    private Point? drag;
    private static readonly Pen Trail = new(RideGauges.Brush("#43D8E9"), 3);
    private static readonly Pen GridPen = new(RideGauges.Brush("#263744"), 1);
    static RideMap() => Http.DefaultRequestHeaders.UserAgent.ParseAdd("MT07-Telemetry-Windows/1.0");
    public RideMap()
    {
        ClipToBounds = true;
        Focusable = true;
        MouseWheel += (_, e) => { Zoom(e.Delta > 0 ? 1 : -1); e.Handled = true; };
        MouseLeftButtonDown += (_, e) => { drag = e.GetPosition(this); CaptureMouse(); };
        MouseLeftButtonUp += (_, _) => { drag = null; ReleaseMouseCapture(); };
        LostMouseCapture += (_, _) => drag = null;
        MouseMove += (_, e) =>
        {
            if (drag == null || !centered) return;
            Point next = e.GetPosition(this);
            Point origin = World(latitude, longitude);
            origin.Offset(drag.Value.X - next.X, drag.Value.Y - next.Y);
            double scale = WorldSize;
            longitude = origin.X / scale * 360 - 180;
            latitude = Math.Atan(Math.Sinh(Math.PI * (1 - 2 * origin.Y / scale))) * 180 / Math.PI;
            latitude = Math.Clamp(latitude, -85.0511, 85.0511);
            follow = false; drag = next; InvalidateVisual();
        };
    }
    private double WorldSize => 256 * Math.Pow(2, zoom);
    private Point World(double lat, double lon)
    {
        double sin = Math.Sin(Math.Clamp(lat, -85.0511, 85.0511) * Math.PI / 180);
        return new Point((lon + 180) / 360 * WorldSize, (.5 - Math.Log((1 + sin) / (1 - sin)) / (4 * Math.PI)) * WorldSize);
    }
    public void Zoom(int delta) { zoom = Math.Clamp(zoom + delta, 2, 19); InvalidateVisual(); }
    public void Follow()
    {
        follow = true;
        if (current?.Valid == true) { latitude = current.Lat; longitude = current.Lon; centered = true; }
        InvalidateVisual();
    }
    public void Online(bool enabled)
    {
        online = enabled;
        if (!enabled) requests.Clear();
        InvalidateVisual();
    }
    internal void Reset()
    {
        route.Clear(); current = null; centered = false; follow = true; InvalidateVisual();
    }
    internal void SetRoute(IEnumerable<Position> points)
    {
        route.Clear(); route.AddRange(points);
        if (route.FirstOrDefault(p => p.Valid) is { } first) { latitude = first.Lat; longitude = first.Lon; centered = true; }
        InvalidateVisual();
    }
    internal void Update(Position? point, bool append)
    {
        current = point;
        if (append && point?.Valid != true && route.Count > 0 && route[^1].Valid)
            route.Add(route[^1] with { Flags = 0 });
        if (point?.Valid == true)
        {
            if (append && (route.Count == 0 || !route[^1].Valid || route[^1].Latitude != point.Latitude || route[^1].Longitude != point.Longitude))
            {
                route.Add(point);
                if (route.Count > 4096) route.RemoveAt(0);
            }
            if (follow || !centered) { latitude = point.Lat; longitude = point.Lon; centered = true; }
        }
        InvalidateVisual();
    }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        double w = ActualWidth, h = ActualHeight;
        dc.DrawRectangle(RideGauges.Brush("#111D26"), null, new Rect(0, 0, w, h));
        for (double x = 0; x < w; x += 48) dc.DrawLine(GridPen, new Point(x, 0), new Point(x, h));
        for (double y = 0; y < h; y += 48) dc.DrawLine(GridPen, new Point(0, y), new Point(w, y));
        if (!centered) { Label(dc, "Waiting for GPS position", 14, h / 2); return; }
        Point center = World(latitude, longitude);
        Point top = new(center.X - w / 2, center.Y - h / 2);
        Point Screen(Position p)
        {
            Point world = World(p.Lat, p.Lon);
            double x = world.X - center.X;
            x -= Math.Round(x / WorldSize) * WorldSize;
            return new Point(x + w / 2, world.Y - top.Y);
        }
        if (online)
        {
            int n = 1 << zoom;
            for (int x = (int)Math.Floor(top.X / 256); x <= (top.X + w) / 256; x++)
            for (int y = (int)Math.Floor(top.Y / 256); y <= (top.Y + h) / 256; y++)
            {
                if (y < 0 || y >= n) continue;
                var key = (zoom, ((x % n) + n) % n, y);
                if (tiles.TryGetValue(key, out var image))
                {
                    if (image != null) dc.DrawImage(image, new Rect(x * 256 - top.X, y * 256 - top.Y, 256, 256));
                }
                else if (requests.Count < 32)
                {
                    tiles[key] = null;
                    requests.Enqueue(key);
                }
            }
            if (!fetching && requests.Count > 0) _ = FetchTiles();
        }
        if (route.Count > 1)
        {
            var geometry = new StreamGeometry();
            using (var context = geometry.Open())
            {
                bool start = true;
                foreach (var point in route)
                {
                    if (!point.Valid) { start = true; continue; }
                    if (start) context.BeginFigure(Screen(point), false, false);
                    else context.LineTo(Screen(point), true, false);
                    start = false;
                }
            }
            dc.DrawGeometry(null, new Pen(RideGauges.Brush("#101419"), 6), geometry);
            dc.DrawGeometry(null, Trail, geometry);
        }
        if (current?.Valid == true)
        {
            Point point = Screen(current);
            dc.DrawEllipse(RideGauges.Brush("#43D8E9"), new Pen(Brushes.White, 2), point, 7, 7);
        }
        Label(dc, online ? "© OpenStreetMap contributors" : "Offline GPS trail", 8, h - 24);
        Label(dc, $"Zoom {zoom}  ·  {(follow ? "Follow" : "Pan")}", 8, 8);
    }
    private void Label(DrawingContext dc, string text, double x, double y)
    {
        var label = new FormattedText(text, System.Globalization.CultureInfo.CurrentCulture, FlowDirection.LeftToRight, new Typeface("Segoe UI"), 12, Brushes.White, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        dc.DrawRoundedRectangle(RideGauges.Brush("#1B222B"), null, new Rect(x, y, label.Width + 12, label.Height + 4), 3, 3);
        dc.DrawText(label, new Point(x + 6, y + 2));
    }
    private async Task FetchTiles()
    {
        fetching = true;
        try
        {
            while (online && requests.TryDequeue(out var key))
            {
                try
                {
                    byte[] data = await Http.GetByteArrayAsync($"https://tile.openstreetmap.org/{key.Z}/{key.X}/{key.Y}.png");
                    using var stream = new MemoryStream(data);
                    var image = new BitmapImage();
                    image.BeginInit(); image.CacheOption = BitmapCacheOption.OnLoad; image.StreamSource = stream; image.EndInit(); image.Freeze();
                    tiles[key] = image;
                }
                catch { /* Offline trail remains usable if the tile service is unavailable. */ }
                if (tiles.Count > 256)
                {
                    var old = tiles.Keys.FirstOrDefault(k => k.Z != zoom);
                    if (old != default) tiles.Remove(old);
                    else tiles.Remove(tiles.Keys.First());
                }
                InvalidateVisual();
            }
        }
        finally { fetching = false; }
    }
}
