using System.Buffers.Binary;

namespace Mt07BleSimulator;

internal static class BletestPackets
{
    private const string UuidPrefix = "4d740700-92b6-4ceb-91e2-9214783b";
    public static readonly Guid Service = Guid.Parse(UuidPrefix + "0101");
    public static readonly Guid Imu = Guid.Parse(UuidPrefix + "0002");
    public static readonly Guid Position = Guid.Parse(UuidPrefix + "0003");
    public static readonly Guid Gps = Guid.Parse(UuidPrefix + "0005");

    public static byte[] EncodeImu(Sample sample)
    {
        byte[] bytes = new byte[16];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, sample.TimestampMs);
        double sr = Math.Sin(sample.Roll);
        double cr = Math.Cos(sample.Roll);
        double gravity = SimulatedRide.Gravity;
        double accelScale = 32768 / (8 * gravity);
        double gyroScale = 32768 * 180 / (1000 * Math.PI);
        WriteCounts(bytes.AsSpan(4), sample.ForwardAcceleration * accelScale);
        WriteCounts(bytes.AsSpan(6), (cr * sample.RightAcceleration - sr * gravity) * accelScale);
        WriteCounts(bytes.AsSpan(8), (-sr * sample.RightAcceleration - cr * gravity) * accelScale);
        WriteCounts(bytes.AsSpan(10), (sample.RollRate + 0.011) * gyroScale);
        WriteCounts(bytes.AsSpan(12), (sr * sample.YawRate - 0.008) * gyroScale);
        WriteCounts(bytes.AsSpan(14), cr * sample.YawRate * gyroScale);
        return bytes;
    }

    public static byte[] EncodePosition(Sample sample)
    {
        byte[] bytes = new byte[20];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, sample.TimestampMs);
        if (sample.PositionValid)
        {
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(4), sample.Latitude);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(8), sample.Longitude);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(12), 250_000);
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(16), (ushort)(sample.Speed * 100));
            bytes[18] = 0x83;
        }
        bytes[19] = sample.PositionValid ? (byte)12 : (byte)3;
        return bytes;
    }

    public static byte[] EncodeGps(Sample sample)
    {
        byte[] bytes = new byte[20];
        uint flags = sample.PositionValid ? 0x80000000u : 0;
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, sample.TimestampMs);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), sample.EpochMs | flags);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(8), (int)Math.Round(sample.NorthVelocity * 1000));
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(12), (int)Math.Round(sample.EastVelocity * 1000));
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(16), sample.PositionValid ? 90u : 2500u);
        return bytes;
    }

    private static void WriteCounts(Span<byte> dest, double counts) =>
        BinaryPrimitives.WriteInt16LittleEndian(dest,
            (short)Math.Clamp(Math.Round(counts), short.MinValue, short.MaxValue));
}
