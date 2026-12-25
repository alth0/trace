using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace Mt07;

public partial class StreetDashboard : UserControl
{
    private sealed record Reading(int? Rpm, int? Gear, double? Speed, string Source,
        double? Coolant, double? Air, int? Power, int? Tcs, double? Decel);
    private Reading? previous;
    private static readonly Brush Green = RideGauges.Brush("#68F3A3");
    private static readonly Brush Bright = RideGauges.Brush("#F2FAFC");
    private static readonly Brush Dim = RideGauges.Brush("#48636E");
    private static readonly Brush NeutralOn = RideGauges.Brush("#164B38");
    private static readonly Brush NeutralOff = RideGauges.Brush("#152D32");
    private static readonly Brush Active = RideGauges.Brush("#53E4D9");
    private static readonly Brush Inactive = RideGauges.Brush("#28404D");
    private static readonly Brush Redline = RideGauges.Brush("#FF5D62");

    public StreetDashboard()
    {
        InitializeComponent();
        for (int i = 0; i < 12; i++)
            DecelBars.Children.Add(new Border
            {
                Height = 4, Margin = new Thickness(0, 0, 0, 1),
                CornerRadius = new CornerRadius(1), Background = Inactive
            });
        Update(null, null, null, null);
    }

    internal void Update(Position? position, Engine? engine, Vehicle? vehicle, double? decel)
    {
        bool front = vehicle?.Has(9) == true;
        bool rear = vehicle?.Has(5) == true;
        bool gps = position?.Valid == true;
        bool temperature = vehicle?.Has(3) == true;
        bool engineFields = vehicle?.Has(0) == true;
        Reading next = new(engine?.Valid == true ? engine.Rpm : null,
            engine?.Valid == true ? engine.Gear : null,
            front ? vehicle!.FrontKmh : rear ? vehicle!.RearKmh : gps ? position!.Kmh : null,
            front ? "FRONT WHEEL" : rear ? "REAR WHEEL" : gps ? "GPS SPEED" : "WHEEL SPEED",
            temperature ? vehicle!.Water : null, temperature ? vehicle!.Air : null,
            vehicle?.Has(10) == true ? vehicle.PwrDash : engineFields ? vehicle!.Pwr : null,
            engineFields ? vehicle!.Tcs : null, decel);
        if (previous == next) return;
        previous = next;
        string Number(double? value) => value.HasValue
            ? Math.Round(value.Value, MidpointRounding.AwayFromZero).ToString("0", CultureInfo.InvariantCulture) : "—";
        RpmValue.Text = Number(next.Rpm);
        RpmValue.Foreground = next.Rpm >= 10500 ? Redline : Active;
        Tachometer.Rpm = next.Rpm ?? -1;
        SpeedValue.Text = Number(next.Speed);
        SpeedSource.Text = next.Source;
        bool neutral = next.Gear == 0;
        GearValue.Text = next.Gear switch { 0 => "N", >= 1 and <= 6 => Number(next.Gear), _ => "—" };
        GearState.Text = next.Gear switch { 0 => "NEUTRAL", 7 => "SHIFTING", >= 1 and <= 6 => "ENGAGED", _ => "UNAVAILABLE" };
        GearValue.Foreground = neutral ? Green : Bright;
        NeutralIndicator.Background = neutral ? NeutralOn : NeutralOff;
        NeutralText.Foreground = neutral ? Green : Dim;
        DecelValue.Text = next.Decel?.ToString("0.0", CultureInfo.InvariantCulture) ?? "—";
        for (int i = 0; i < DecelBars.Children.Count; i++)
            ((Border)DecelBars.Children[i]).Background = next.Decel >= 11.5 - i ? Active : Inactive;
        CoolantValue.Text = Number(next.Coolant) + " °C";
        AirValue.Text = Number(next.Air) + " °C";
        PowerValue.Text = Number(next.Power);
        TcsValue.Text = Number(next.Tcs);
    }
}
