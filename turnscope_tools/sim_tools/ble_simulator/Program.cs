using System.Buffers.Binary;
using Mt07BleSimulator;

if (args is ["--self-test"])
{
    CheckPackets();
    return 0;
}
if (args.Length != 0)
{
    Console.WriteLine("Usage: TurnScopeLabBleSimulator [--self-test]");
    return args is ["--help"] ? 0 : 1;
}

using var stop = new CancellationTokenSource();
ConsoleCancelEventHandler onCancel = (_, eventArgs) =>
{
    eventArgs.Cancel = true;
    stop.Cancel();
};
Console.CancelKeyPress += onCancel;
try
{
    await BleServer.RunAsync(stop.Token);
    return 0;
}
catch (OperationCanceledException) when (stop.IsCancellationRequested)
{
    Console.WriteLine("Simulator stopped.");
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
finally
{
    Console.CancelKeyPress -= onCancel;
}

static void CheckPackets()
{
    var ride = new SimulatedRide();
    Sample idle = ride.At(0, true);
    Check(Convert.ToHexString(BletestPackets.EncodeImu(idle)) == "000000000000000000F01500F1FF0000",
        "stationary IMU wire format");
    Check(BletestPackets.EncodePosition(idle).AsSpan(18).SequenceEqual(new byte[] { 0x83, 12 }),
        "GPS fix metadata");
    Check(BinaryPrimitives.ReadUInt32LittleEndian(BletestPackets.EncodeGps(idle).AsSpan(4))
        == (idle.EpochMs | 0x80000000u), "valid GPS epoch");

    Sample sample = idle;
    for (int tick = 1; tick <= 20 * 60; tick++)
    {
        sample = ride.At(tick / 60.0, true);
    }
    byte[] outage = BletestPackets.EncodePosition(sample);
    byte[] replay = BletestPackets.EncodeGps(sample);
    Check(sample.Roll < -0.5 && !sample.PositionValid, "left turn during GPS outage");
    Check(outage.AsSpan(4, 15).SequenceEqual(new byte[15]) && outage[19] == 3,
        "invalid fix clears position fields");
    Check(BinaryPrimitives.ReadUInt32LittleEndian(replay.AsSpan(4)) == sample.EpochMs,
        "invalid GPS epoch has no validity bit");

    Sample reset = ride.At(22.5, false);
    Check(reset.Speed == 0 && reset.PositionValid && reset.TimestampMs == 22500,
        "a new subscription starts stationary with continuous uptime");
    Console.WriteLine("IMU and GPS packet checks passed.");
}

static void Check(bool condition, string description)
{
    if (!condition)
    {
        throw new InvalidOperationException($"Self-test failed: {description}.");
    }
}
