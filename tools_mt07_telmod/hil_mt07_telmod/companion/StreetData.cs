using System.Diagnostics;

namespace Mt07Hil;

internal sealed record StreetData(int? Rpm, int? Gear, double? Speed, string SpeedSource,
    double? Coolant, double? Air, int? Power, int? Tcs, double? Decel)
{
    public static StreetData Empty { get; } = new(null, null, null, "WHEEL SPEED", null, null, null, null, null);

    public static StreetData FromCommand(ExpectedCan? command, double? decel = null)
    {
        if (command == null) return Empty;
        bool engine = command.Enabled(0);
        bool front = command.Enabled(7);
        bool rear = command.Enabled(4);
        bool temperature = command.Enabled(2);
        return new(engine ? command.Rpm : null, engine ? command.Gear : null,
            front ? command.Front / 100.0 : rear ? command.Rear / 100.0 : null,
            front ? "FRONT WHEEL" : rear ? "REAR WHEEL" : "WHEEL SPEED",
            temperature ? command.Water * .625 - 30 : null, temperature ? command.Air * .625 - 30 : null,
            command.Enabled(8) ? command.DashPwr : engine ? command.Pwr : null,
            engine ? command.Tcs : null, decel);
    }

    public static StreetData FromReceiver(Observation? observation, long now, double? decel = null)
    {
        if (observation == null) return Empty;
        bool Recent(long tick) => tick != 0 && Stopwatch.GetElapsedTime(tick, now).TotalMilliseconds < 1000;
        var engine = observation.Engine;
        var vehicle = Recent(observation.VehicleTick) ? observation.Vehicle : null;
        bool engineValid = engine?.Valid == true && Recent(observation.EngineTick);
        bool front = vehicle?.Has(9) == true;
        bool rear = vehicle?.Has(5) == true;
        bool temperature = vehicle?.Has(3) == true;
        bool engineFields = vehicle?.Has(0) == true;
        return new(engineValid ? engine!.Rpm : engine?.Valid == false ? 0 : null,
            engineValid ? engine!.Gear : null,
            front ? vehicle!.FrontKmh : rear ? vehicle!.RearKmh : null,
            front ? "FRONT WHEEL" : rear ? "REAR WHEEL" : "WHEEL SPEED",
            temperature ? vehicle!.Water : null, temperature ? vehicle!.Air : null,
            vehicle?.Has(10) == true ? vehicle.PwrDash : engineFields ? vehicle!.Pwr : null,
            engineFields ? vehicle!.Tcs : null, decel);
    }
}
