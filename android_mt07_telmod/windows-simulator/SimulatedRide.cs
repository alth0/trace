namespace Mt07BleSimulator;

internal readonly record struct Sample(
    uint TimestampMs, uint EpochMs, double Roll, double RollRate, double YawRate,
    double ForwardAcceleration, double RightAcceleration, double Speed,
    double NorthVelocity, double EastVelocity, int Latitude, int Longitude, bool PositionValid);

/// <summary>Repeat a level-road ride with two quick roll reversals and loss of GPS fix.</summary>
internal sealed class SimulatedRide
{
    public const double Gravity = 9.80665;
    private const double CycleSeconds = 36;
    private const double DegreesPerMeter = 360 / (2 * Math.PI * 6_371_000);
    private const double OriginLatitude = 50;
    private const double OriginLongitude = 10;

    private double? startedAt;
    private double previousElapsed;
    private double heading;
    private double northMeters;
    private double eastMeters;

    public Sample At(double uptime, bool subscribed)
    {
        if (!subscribed)
        {
            startedAt = null;
            previousElapsed = heading = northMeters = eastMeters = 0;
        }
        else
        {
            startedAt ??= uptime;
        }

        double elapsed = uptime - (startedAt ?? uptime);
        double step = elapsed - previousElapsed;
        var (midSpeed, midYaw) = Motion((elapsed + previousElapsed) / 2 % CycleSeconds);
        double midHeading = heading + 0.5 * midYaw.Value * step;
        heading += midYaw.Value * step;
        northMeters += midSpeed.Value * Math.Cos(midHeading) * step;
        eastMeters += midSpeed.Value * Math.Sin(midHeading) * step;
        previousElapsed = elapsed;

        double phase = elapsed % CycleSeconds;
        var (speed, yaw) = Motion(phase);
        double right = speed.Value * yaw.Value;
        double rightRate = speed.Rate * yaw.Value + speed.Value * yaw.Rate;
        double roll = Math.Atan2(right, Gravity);
        double rollRate = Gravity * rightRate / (Gravity * Gravity + right * right);
        double latitude = OriginLatitude + northMeters * DegreesPerMeter;
        double longitude = OriginLongitude + eastMeters * DegreesPerMeter
            / Math.Cos(OriginLatitude * Math.PI / 180);
        ulong uptimeMs = (ulong)(uptime * 1000);
        return new Sample(unchecked((uint)uptimeMs), (uint)((123_000_000 + uptimeMs) % 604_800_000),
            roll, rollRate, yaw.Value, speed.Rate, right, speed.Value,
            speed.Value * Math.Cos(heading), speed.Value * Math.Sin(heading),
            (int)Math.Round(latitude * 1e7), (int)Math.Round(longitude * 1e7),
            phase < 18.9 || phase >= 22.4);
    }

    private static (Profile Speed, Profile Yaw) Motion(double phase)
    {
        Profile speed = 12 * (Transition(phase, 8, 3) - Transition(phase, 28, 3));
        Profile yaw = 0.50 * Transition(phase, 13, 1.2)
            - 0.96 * Transition(phase, 17, 0.90)
            + 1.00 * Transition(phase, 21, 0.65)
            - 0.54 * Transition(phase, 25, 1.15);
        return (speed, yaw);
    }

    private static Profile Transition(double time, double start, double duration)
    {
        double u = Math.Clamp((time - start) / duration, 0, 1);
        return new Profile(u * u * (3 - 2 * u), 6 * u * (1 - u) / duration);
    }

    private readonly record struct Profile(double Value, double Rate)
    {
        public static Profile operator *(double scale, Profile p) =>
            new(scale * p.Value, scale * p.Rate);

        public static Profile operator +(Profile a, Profile b) =>
            new(a.Value + b.Value, a.Rate + b.Rate);

        public static Profile operator -(Profile a, Profile b) =>
            new(a.Value - b.Value, a.Rate - b.Rate);
    }
}
