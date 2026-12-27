using System.Diagnostics;
using System.Globalization;
using System.Windows;
using System.Windows.Media;
using System.Windows.Controls;
using Mt07;

namespace Mt07Hil;

public partial class StreetWindow : Window
{
    private readonly MainWindow bench;
    private readonly RpmSweep sweep = new();
    private StreetData? lastData;
    private TimeSpan? lastRenderingTime;
    private long rateStarted;
    private int frameCount;
    private int lastSource = -1;
    private static readonly Brush NeutralGreen = Brush("#68F3A3");
    private readonly DecelerationWindow deceleration = new();
    private static readonly Brush LitDecel = Brush("#53E4D9");
    private static readonly Brush DarkDecel = Brush("#28404D");
    private static readonly Brush Bright = Brush("#F2FAFC");
    private static readonly Brush Dim = Brush("#48636E");
    private static readonly Brush NeutralOn = Brush("#164B38");
    private static readonly Brush NeutralOff = Brush("#152D32");

    private static Brush Brush(string color)
    {
        var brush = new SolidColorBrush((Color)ColorConverter.ConvertFromString(color));
        brush.Freeze();
        return brush;
    }

    public StreetWindow(MainWindow bench)
    {
        this.bench = bench;
        InitializeComponent();
        SourceInitialized += (_, _) => MainWindow.ApplyDarkTitle(this);
        SourcePicker.SelectedIndex = 0;
        for (int i = 0; i < 12; i++) DecelBars.Children.Add(new Border
        {
            Height = 4, Margin = new Thickness(0, 0, 0, 1), CornerRadius = new CornerRadius(1), Background = DarkDecel
        });
        Loaded += (_, _) => CompositionTarget.Rendering += RenderFrame;
        Unloaded += (_, _) => CompositionTarget.Rendering -= RenderFrame;
        Refresh(Stopwatch.GetTimestamp(), false);
    }

    private void Receiver_Click(object sender, RoutedEventArgs e)
    {
        SourcePicker.SelectedIndex = 1;
        bench.OpenValidation();
    }

    private void RenderFrame(object? sender, EventArgs e)
    {
        if (!IsVisible || WindowState == WindowState.Minimized)
        {
            rateStarted = 0;
            return;
        }
        if (e is RenderingEventArgs rendering)
        {
            if (lastRenderingTime == rendering.RenderingTime) return;
            lastRenderingTime = rendering.RenderingTime;
        }
        long now = Stopwatch.GetTimestamp();
        if (rateStarted == 0) { rateStarted = now; frameCount = 0; }
        frameCount++;
        double elapsed = Stopwatch.GetElapsedTime(rateStarted, now).TotalSeconds;
        if (elapsed >= 1)
        {
            RenderRate.Text = $"{frameCount / elapsed:0} FPS";
            rateStarted = now;
            frameCount = 0;
        }
        Refresh(now, lastSource == SourcePicker.SelectedIndex);
    }

    private void Refresh(long now, bool animate)
    {
        string clock = DateTime.Now.ToString("HH:mm", CultureInfo.InvariantCulture);
        if (Clock.Text != clock) Clock.Text = clock;
        if (lastSource != SourcePicker.SelectedIndex) deceleration.Reset();
        lastSource = SourcePicker.SelectedIndex;
        if (SourcePicker.SelectedIndex == 1)
        {
            var observation = bench.ReceiverSnapshot;
            SourceStatus.Text = observation == null ? "Connect TurnScope-Core in Validation" : "Live received CAN telemetry · BLE";
            var vehicle = observation != null && observation.VehicleTick != 0 &&
                Stopwatch.GetElapsedTime(observation.VehicleTick, now).TotalMilliseconds < 1000 ? observation.Vehicle : null;
            Update(StreetData.FromReceiver(observation, now, deceleration.Update(vehicle)), now, animate);
        }
        else
        {
            SourceStatus.Text = bench.Generating ? "Generator command · CAN running" : "Generator preview · CAN paused";
            var command = bench.StreetPreview();
            uint time = unchecked((uint)Environment.TickCount64);
            var value = deceleration.Update(time, command?.Enabled(4) == true ? command.Rear / 100.0 : null,
                command?.Enabled(7) == true ? command.Front / 100.0 : null);
            Update(StreetData.FromCommand(command, value), now, animate);
        }
    }

    internal void Display(StreetData data) => Update(data, Stopwatch.GetTimestamp(), false);

    private void Update(StreetData data, long now, bool animate)
    {
        sweep.SetTarget(data.Rpm ?? -1, now, animate);
        double rpm = sweep.ValueAt(now);
        if (Tachometer.Rpm != rpm) Tachometer.Rpm = rpm;
        if (lastData == data) return;
        lastData = data;
        string Number(double? value) => value.HasValue ? Math.Round(value.Value, MidpointRounding.AwayFromZero).ToString("0", CultureInfo.InvariantCulture) : "—";
        string Temperature(double? value) => value.HasValue ? $"{Number(value)} °C" : "— °C";
        RpmValue.Text = Number(data.Rpm);
        SpeedValue.Text = Number(data.Speed);
        SpeedSource.Text = data.SpeedSource;
        bool neutral = data.Gear == 0;
        GearValue.Text = data.Gear switch { 0 => "N", >= 1 and <= 6 => Number(data.Gear), _ => "—" };
        GearState.Text = data.Gear switch { 0 => "NEUTRAL", 7 => "SHIFTING", >= 1 and <= 6 => "ENGAGED", _ => "UNAVAILABLE" };
        GearValue.Foreground = neutral ? NeutralGreen : Bright;
        NeutralIndicator.Background = neutral ? NeutralOn : NeutralOff;
        NeutralText.Foreground = neutral ? NeutralGreen : Dim;
        DecelValue.Text = data.Decel.HasValue ? data.Decel.Value.ToString("0.0", CultureInfo.InvariantCulture) : "—";
        for (int i = 0; i < DecelBars.Children.Count; i++)
            ((Border)DecelBars.Children[i]).Background = data.Decel >= 11.5 - i ? LitDecel : DarkDecel;
        CoolantValue.Text = Temperature(data.Coolant);
        AirValue.Text = Temperature(data.Air);
        PowerValue.Text = Number(data.Power);
        TcsValue.Text = Number(data.Tcs);
    }

    protected override void OnClosed(EventArgs e)
    {
        CompositionTarget.Rendering -= RenderFrame;
        base.OnClosed(e);
    }
}
