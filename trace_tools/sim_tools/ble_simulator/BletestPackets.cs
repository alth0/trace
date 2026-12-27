using System.Runtime.InteropServices;

namespace Mt07BleSimulator;

internal static class BletestPackets
{
    private const string UuidPrefix = "4d740700-92b6-4ceb-91e2-9214783b";
    public static readonly Guid Service = Guid.Parse(UuidPrefix + "0101");
    public static readonly Guid Imu = Guid.Parse(UuidPrefix + "0002");
    public static readonly Guid Position = Guid.Parse(UuidPrefix + "0003");
    public static readonly Guid Gps = Guid.Parse(UuidPrefix + "0005");

    private const string NativeLibrary = "mt07_ble_payload";

    [DllImport(NativeLibrary, CallingConvention = CallingConvention.Cdecl)]
    private static extern void mt07_encode_imu([Out] byte[] bytes, uint timestamp,
        double ax, double ay, double az, double gx, double gy, double gz);

    [DllImport(NativeLibrary, CallingConvention = CallingConvention.Cdecl)]
    private static extern void mt07_encode_position([Out] byte[] bytes, uint timestamp,
        int latitude, int longitude, int speedMmS, byte valid);

    [DllImport(NativeLibrary, CallingConvention = CallingConvention.Cdecl)]
    private static extern void mt07_encode_gps([Out] byte[] bytes, uint timestamp,
        uint epoch, int northMmS, int eastMmS, byte valid);

    public static byte[] EncodeImu(Sample sample)
    {
        byte[] bytes = new byte[16];
        double sr = Math.Sin(sample.Roll);
        double cr = Math.Cos(sample.Roll);
        double gravity = SimulatedRide.Gravity;
        mt07_encode_imu(bytes, sample.TimestampMs, sample.ForwardAcceleration,
            cr * sample.RightAcceleration - sr * gravity, -sr * sample.RightAcceleration - cr * gravity,
            sample.RollRate + 0.011, sr * sample.YawRate - 0.008, cr * sample.YawRate);
        return bytes;
    }

    public static byte[] EncodePosition(Sample sample)
    {
        byte[] bytes = new byte[20];
        mt07_encode_position(bytes, sample.TimestampMs, sample.Latitude, sample.Longitude,
            (int)(sample.Speed * 1000), sample.PositionValid ? (byte)1 : (byte)0);
        return bytes;
    }

    public static byte[] EncodeGps(Sample sample)
    {
        byte[] bytes = new byte[20];
        mt07_encode_gps(bytes, sample.TimestampMs, sample.EpochMs,
            (int)Math.Round(sample.NorthVelocity * 1000), (int)Math.Round(sample.EastVelocity * 1000),
            sample.PositionValid ? (byte)1 : (byte)0);
        return bytes;
    }

}
