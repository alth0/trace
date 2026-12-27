using System.Buffers.Binary;
using System.Globalization;

namespace Mt07;

internal enum Source { Telemetry, BleTest, Simulator }

internal sealed record Imu(uint Time, short Ax, short Ay, short Az, short Gx, short Gy, short Gz);
internal sealed record Position(uint Time, int Latitude, int Longitude, int Altitude, ushort Speed, byte Flags, byte Satellites)
{
    public bool Valid => (Flags & 128) != 0;
    public int Fix => Flags & 15;
    public double Lat => Latitude * 1e-7;
    public double Lon => Longitude * 1e-7;
    public double Kmh => Speed * .036;
}
internal sealed record Gps(uint Time, uint EpochFlags, int North, int East, uint Accuracy)
{
    public bool Valid => (EpochFlags & 0x80000000) != 0;
}
internal sealed record Lean(uint Time, short Roll, short Pitch, byte Mode);
internal sealed record Engine(uint Time, ushort Rpm, byte Gear, bool Valid);
internal sealed record Vehicle(uint Time, ushort Mask, byte GearTcs, byte Flags, byte RearPulses,
    byte WaterRaw, byte AirRaw, ushort RearRaw, ushort FrontRaw, ushort ApsRaw, ushort TpsRaw, byte CommandRaw)
{
    public bool Has(int signal) => (Mask & (1 << signal)) != 0;
    public int EcuGear => GearTcs & 7;
    public int Tcs => GearTcs >> 3 & 15;
    public int Pwr => (Flags & 3) + 1;
    public int PwrDash => (Flags >> 2 & 3) + 1;
    public bool Starter => (Flags & 16) != 0;
    public bool FirstStart => (Flags & 32) != 0;
    public bool Brake => (Flags & 64) != 0;
    public bool Neutral => (Flags & 128) != 0;
    public double Water => WaterRaw * .625 - 30;
    public double Air => AirRaw * .625 - 30;
    public double RearKmh => RearRaw / 100.0;
    public double FrontKmh => FrontRaw / 100.0;
    public double Aps => ApsRaw * 100.0 / 31672;
    public double Tps => TpsRaw * 100.0 / 2310.4;
    public double CommandedTps => CommandRaw * 100.0 / 144.4;
}
// Derive a numeric deceleration magnitude from a short window of wheel-speed
// snapshots. Rear speed is preferred because its source updates at 20 Hz.
internal sealed class DecelerationWindow
{
    private readonly List<(uint Time, double Speed)> samples = [];
    private int source;
    private double? value;

    public void Reset() { samples.Clear(); source = 0; value = null; }
    public double? Update(Vehicle? sample) => Update(sample?.Time ?? 0,
        sample?.Has(5) == true ? sample.RearKmh : null,
        sample?.Has(9) == true ? sample.FrontKmh : null);

    public double? Update(uint time, double? rearKmh, double? frontKmh)
    {
        double? speed = rearKmh ?? frontKmh;
        int nextSource = rearKmh.HasValue ? 1 : frontKmh.HasValue ? 2 : 0;
        if (!speed.HasValue) { Reset(); return null; }
        if (source != nextSource || (samples.Count > 0 &&
            unchecked((int)(time - samples[^1].Time)) is < 0 or > 500)) Reset();
        source = nextSource;
        if (samples.Count > 0 && samples[^1].Time == time) return value;
        samples.Add((time, speed.Value / 3.6));
        while (samples.Count > 1 && unchecked(time - samples[1].Time) >= 200)
            samples.RemoveAt(0);
        uint dt = unchecked(time - samples[0].Time);
        value = dt is >= 200 and <= 500
            ? Math.Max(0, (samples[0].Speed - samples[^1].Speed) * 1000 / dt) : null;
        return value;
    }
}

internal sealed record Battery(uint Time, ushort Millivolts, bool Valid);
internal sealed record Calibration(uint Time, short Roll, short Pitch, short Yaw, byte State);
internal sealed record GyroCalibration(uint Time, byte X, byte Y, byte Z, byte State, bool Applied);
internal sealed record Foc(uint Time, sbyte Ax, sbyte Ay, sbyte Az, short Gx, short Gy, short Gz, byte State, bool Applied);

internal sealed record Packet(byte Tag, byte[] Payload, object Value)
{
    public uint Time => BinaryPrimitives.ReadUInt32LittleEndian(Payload);
}

internal static class Protocol
{
    public static readonly byte[] Header = "MT07LOG\u0001"u8.ToArray();
    public const string CsvHeader = "kind,timestamp_ms,ax_raw,ay_raw,az_raw,gx_raw,gy_raw,gz_raw,gps_epoch_ms,north_mm_s,east_mm_s,speed_accuracy_mm_s,position_valid,latitude_e7,longitude_e7,altitude_mm,ground_speed_cm_s,fix_type,satellites,marked";
    public const string CanHeader = "Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8";
    public static Guid Uuid(int tag) => Guid.Parse($"4d740700-92b6-4ceb-91e2-9214783b{tag:x4}");
    public static Guid Service(Source source) => Uuid(source == Source.Simulator ? 0x101 : 1);
    public static string? Name(Source source) => source switch { Source.Telemetry => "TurnScope-Core", Source.BleTest => "TurnScope-BLE", _ => null };
    public static bool MatchesName(Source source, string? name) => source switch
    {
        Source.Telemetry => name is "TurnScope-Core" or "StreetScope-Core" or "MT07-LEAN",
        Source.BleTest => name is "TurnScope-BLE" or "StreetScope-BLE" or "MT07-BLE",
        _ => true
    };
    public static int Size(int tag) => tag switch { 2 => 16, 3 => 20, 4 => 9, 5 => 20, 6 => 11, 8 => 8, 9 => 9, 10 => 7, 11 => 15, 12 => 20, _ => 0 };
    public static bool Recordable(int tag) => tag is 2 or 3 or 4 or 5 or 6 or 8 or 12;
    public static string Mode(byte mode) => mode switch { 0 => "Initializing", 1 => "Gyro only", 2 => "Gravity aided", 3 => "GPS aided", _ => "Unknown" };

    public static Packet? Decode(byte tag, byte[] p)
    {
        if (Size(tag) == 0 || p.Length != Size(tag)) return null;
        uint U32(int i) => BinaryPrimitives.ReadUInt32LittleEndian(p.AsSpan(i));
        int I32(int i) => BinaryPrimitives.ReadInt32LittleEndian(p.AsSpan(i));
        short I16(int i) => BinaryPrimitives.ReadInt16LittleEndian(p.AsSpan(i));
        ushort U16(int i) => BinaryPrimitives.ReadUInt16LittleEndian(p.AsSpan(i));
        uint t = U32(0);
        object value = tag switch
        {
            2 => new Imu(t, I16(4), I16(6), I16(8), I16(10), I16(12), I16(14)),
            3 => new Position(t, I32(4), I32(8), I32(12), U16(16), p[18], p[19]),
            4 => new Lean(t, I16(4), I16(6), p[8]),
            5 => new Gps(t, U32(4), I32(8), I32(12), U32(16)),
            6 => new Calibration(t, I16(4), I16(6), I16(8), p[10]),
            8 => new Engine(t, U16(4), p[6], p[7] == 1),
            9 => new GyroCalibration(t, p[4], p[5], p[6], p[7], p[8] == 1),
            10 => new Battery(t, U16(4), p[6] == 1),
            11 => new Foc(t, (sbyte)p[4], (sbyte)p[5], (sbyte)p[6], I16(7), I16(9), I16(11), p[13], p[14] == 1),
            12 => new Vehicle(t, U16(4), p[6], p[7], p[8], p[9], p[10], U16(11), U16(13), U16(15), U16(17), p[19]),
            _ => throw new InvalidOperationException()
        };
        return new Packet(tag, p, value);
    }

    public static string? Csv(Packet packet, bool marked)
    {
        var fields = new string?[20];
        void Set(string kind, int offset, params long[] values)
        {
            fields[0] = kind;
            fields[1] = packet.Time.ToString(CultureInfo.InvariantCulture);
            for (int i = 0; i < values.Length; i++)
                fields[offset + i] = values[i].ToString(CultureInfo.InvariantCulture);
            fields[19] = marked ? "1" : "0";
        }
        switch (packet.Value)
        {
            case Imu s: Set("imu", 2, s.Ax, s.Ay, s.Az, s.Gx, s.Gy, s.Gz); break;
            case Position s: Set("position", 12, s.Valid ? 1 : 0, s.Latitude, s.Longitude, s.Altitude, s.Speed, s.Fix, s.Satellites); break;
            case Gps s: Set("gps", 8, s.EpochFlags & 0x7fffffff, s.North, s.East, s.Accuracy, s.Valid ? 1 : 0); break;
            default: return null;
        }
        return string.Join(",", fields);
    }

    public static (uint Drops, string[] Rows)? CanRows(byte[] bytes)
    {
        if (bytes.Length < 4 || (bytes.Length - 4) % 21 != 0 || bytes.Length > 214) return null;
        var rows = new List<string>();
        for (int offset = 4; offset < bytes.Length; offset += 21)
        {
            var data = bytes.AsSpan(offset, 21);
            ulong time = BinaryPrimitives.ReadUInt64LittleEndian(data);
            uint id = BinaryPrimitives.ReadUInt32LittleEndian(data[8..]);
            int length = data[12];
            bool extended = (id & 0x80000000) != 0;
            if (length > 8 || (id & 0x7fffffff) > (extended ? 0x1fffffff : 0x7ff)) return null;
            var line = FormattableString.Invariant($"{time},{id & 0x1fffffff:X8},{((id & 0x80000000) != 0 ? "true" : "false")},Rx,0,{length}");
            for (int i = 0; i < 8; i++) line += $",{(i < length ? data[13 + i] : 0):X2}";
            rows.Add(line);
        }
        return (BinaryPrimitives.ReadUInt32LittleEndian(bytes), rows.ToArray());
    }
}
