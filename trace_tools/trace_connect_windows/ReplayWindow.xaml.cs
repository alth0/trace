using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Shapes;
using System.Windows.Threading;

namespace Mt07;

public partial class ReplayWindow : Window
{
    private readonly ReplayLog log;
    private readonly DispatcherTimer timer;
    private readonly Stopwatch clock = new();
    private double start;
    private bool playing;
    internal ReplayWindow(ReplayLog log, string name)
    {
        this.log = log;
        InitializeComponent();
        SourceInitialized += (_, _) => WindowAppearance.Apply(this);
        FileLabel.Text = name + (log.Partial ? " · incomplete final packet ignored" : "");
        Timeline.Maximum = Math.Max(1, log.Duration);
        Map.SetRoute(log.Route);
        History.Load(log);
        Stats.Text = log.Metrics.Summary;
        VehicleCard.Visibility = log.HasVehicle ? Visibility.Visible : Visibility.Collapsed;
        MarkerLabel.Text = log.Markers.Count == 1 ? "1 marked event" : $"{log.Markers.Count} marked events";
        PreviousMark.IsEnabled = NextMark.IsEnabled = log.Markers.Count > 0;
        PlayButton.IsEnabled = log.Duration > 0;
        timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(33) };
        timer.Tick += (_, _) =>
        {
            double next = start + speed * clock.Elapsed.TotalMilliseconds;
            Timeline.Value = Math.Min(next, log.Duration);
            if (next >= log.Duration) Pause();
        };
        Closed += (_, _) => timer.Stop();
        RenderFrame();
    }
    private double speed = 1;
    private void Rate_Click(object sender, RoutedEventArgs e)
    {
        speed = speed switch { 1 => 2, 2 => 4, 4 => .5, _ => 1 };
        Rate.Content = $"{speed}×";
        Seek(Timeline.Value);
    }
    private void Play_Click(object sender, RoutedEventArgs e)
    {
        if (playing) { Pause(); return; }
        if (Timeline.Value >= log.Duration) Timeline.Value = 0;
        start = Timeline.Value; clock.Restart(); playing = true; timer.Start(); PlayButton.Content = "Pause";
    }
    private void Pause() { playing = false; timer.Stop(); clock.Stop(); PlayButton.Content = "Play"; }
    private void Seek(double value)
    {
        Timeline.Value = Math.Clamp(value, 0, log.Duration);
        if (playing) { start = Timeline.Value; clock.Restart(); }
    }
    private void Timeline_Changed(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (Map == null || PlaybackTime == null) return;
        // A user drag can occur while playing; only rebase if it differs from the playback clock.
        if (playing && Math.Abs(e.NewValue - (start + speed * clock.Elapsed.TotalMilliseconds)) > 100)
        { start = e.NewValue; clock.Restart(); }
        RenderFrame();
    }
    private void RenderFrame()
    {
        long time = (long)Timeline.Value;
        var (position, lean, engine, vehicle) = log.Frame(time);
        Gauges.Update(lean, position, engine, vehicle);
        VehicleGauges.Update(vehicle, engine);
        History.CursorTime = time;
        Map.Update(position, false);
        PlaybackTime.Text = $"{TimeSpan.FromMilliseconds(time):hh\\:mm\\:ss\\.fff} / {TimeSpan.FromMilliseconds(log.Duration):hh\\:mm\\:ss\\.fff}";
        PositionText.Text = position?.Valid == true ? $"{position.Lat:F7}, {position.Lon:F7}  ·  {position.Kmh:F1} km/h" : "No valid GPS position";
    }
    private void MarkerTrack_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        MarkerTrack.Children.Clear();
        if (log.Duration <= 0) return;
        foreach (long time in log.Markers)
        {
            var marker = new Rectangle { Width = 5, Height = 10, RadiusX = 2, RadiusY = 2, Fill = RideGauges.Brush("#FFD166"), ToolTip = $"{time / 1000.0:F2} s", Cursor = Cursors.Hand };
            Canvas.SetLeft(marker, Math.Clamp(time / (double)log.Duration * MarkerTrack.ActualWidth - 2, 0, Math.Max(0, MarkerTrack.ActualWidth - 5)));
            marker.MouseLeftButtonDown += (_, _) => Seek(time);
            MarkerTrack.Children.Add(marker);
        }
    }
    private void Back_Click(object sender, RoutedEventArgs e) => Seek(Timeline.Value - 5000);
    private void Forward_Click(object sender, RoutedEventArgs e) => Seek(Timeline.Value + 5000);
    private void PreviousMarker_Click(object sender, RoutedEventArgs e) => Seek(log.Markers.LastOrDefault(t => t < Timeline.Value - 1));
    private void NextMarker_Click(object sender, RoutedEventArgs e) => Seek(log.Markers.FirstOrDefault(t => t > Timeline.Value + 1, log.Duration));
    private void ZoomOut_Click(object sender, RoutedEventArgs e) => Map.Zoom(-1);
    private void ZoomIn_Click(object sender, RoutedEventArgs e) => Map.Zoom(1);
    private void Follow_Click(object sender, RoutedEventArgs e) => Map.Follow();
    private void MapOnline_Changed(object sender, RoutedEventArgs e) => Map?.Online(MapOnline.IsChecked == true);
    protected override void OnPreviewKeyDown(KeyEventArgs e)
    {
        if (e.Key == Key.Left) { Seek(Timeline.Value - 1000); e.Handled = true; }
        if (e.Key == Key.Right) { Seek(Timeline.Value + 1000); e.Handled = true; }
        if (e.Key == Key.Space) { Play_Click(this, new RoutedEventArgs()); e.Handled = true; }
        base.OnPreviewKeyDown(e);
    }
}
