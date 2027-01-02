namespace Mt07;

// BLE notifications, recording boundaries and marks share one ordering lock.
internal sealed class TelemetrySession
{
    private readonly object gate = new();
    private readonly Dictionary<byte, (Packet Packet, long Arrived)> latest = [];
    private readonly Dictionary<byte, Queue<long>> arrivals = [];
    private RideMetrics metrics = new();
    private Capture? capture;
    private BleLink? current;
    private long started;
    private int imuInterval;

    public Capture? Recording { get { lock (gate) return capture; } }

    public void Attach(BleLink? link)
    {
        lock (gate)
        {
            current = link;
            imuInterval = 0;
            nextReport = 0;
            latest.Clear();
            arrivals.Clear();
            metrics = new();
            if (link != null) link.Received += (tag, bytes) => Receive(link, tag, bytes);
        }
    }

    private void Receive(BleLink sender, byte tag, byte[] bytes)
    {
        lock (gate)
        {
            if (sender != current) return;
            if (tag == 7) { capture?.AppendCan(bytes); return; }
            if (Protocol.Decode(tag, bytes) is not { } packet) return;
            long now = Environment.TickCount64;
            if (tag == 2 && latest.TryGetValue(tag, out var previous))
                imuInterval = unchecked((int)(packet.Time - previous.Packet.Time));
            latest[tag] = (packet, now);
            if (!arrivals.TryGetValue(tag, out var times)) arrivals[tag] = times = new();
            times.Enqueue(now);
            Trim(times, now);
            metrics.Observe(packet.Value);
            capture?.Append(packet);
        }
    }

    private static void Trim(Queue<long> times, long now)
    {
        while (times.TryPeek(out var oldest) && now - oldest >= 1000) times.Dequeue();
    }

    public void Start(Source source, bool can)
    {
        lock (gate)
        {
            if (capture != null || current?.Ready != true) throw new InvalidOperationException("Connection unavailable.");
            capture = new Capture(source, can, latest.TryGetValue(6, out var item) ? item.Packet : null);
            started = Environment.TickCount64;
            nextReport = 0;
            metrics = new();
        }
    }

    public Capture? TakeRecording()
    {
        lock (gate)
        {
            var previous = capture;
            capture = null;
            return previous;
        }
    }

    public void Mark() { lock (gate) capture?.Mark(); }

    private T? Get<T>(byte tag, long now, int limit = int.MaxValue) where T : class =>
        latest.TryGetValue(tag, out var entry) && now - entry.Arrived <= limit ? entry.Packet.Value as T : null;

    internal sealed record Snapshot(Position? Position, Lean? Lean, Engine? Engine, Vehicle? Vehicle, Battery? Battery,
        Imu? Imu, Gps? Gps, Calibration? Mount, GyroCalibration? Gyro, Foc? Foc, string Health,
        string Rates, string Summary, TimeSpan Elapsed)
    {
        public bool Calibrating => Mount?.State is 1 or 2 || Gyro?.State is 1 or 2 || Foc?.State is 1 or 2;
    }

    private string health = "", rates = "", summary = "";
    private long nextReport;
    public Snapshot Read(bool ready)
    {
        lock (gate)
        {
            long now = Environment.TickCount64;
            var vehicle = Get<Vehicle>(12, now, 1000);
            var position = Get<Position>(3, now, 2000);
            var lean = Get<Lean>(4, now, 2000);
            if (now >= nextReport)
            {
                nextReport = now + 250;
                string State(byte tag, bool valid, int timeout = 2000) =>
                    !ready || current?.Has(tag) != true ? "unavailable" :
                    !latest.TryGetValue(tag, out var x) ? "waiting" :
                    now - x.Arrived > timeout ? "stale" : valid ? "OK" : "invalid";
                health = $"CAN  {State(12, vehicle?.Mask > 0, 1000)}     ·     IMU  {State(2, true)}     ·     GNSS  {State(3, position?.Valid == true)}     ·     Attitude  {State(4, lean?.Mode is >= 1 and <= 3)}";
                rates = string.Join("\n", new (byte Tag, string Name)[] { (2,"IMU"), (3,"Position"), (5,"Velocity"), (4,"Attitude"), (8,"Engine"), (12,"CAN") }
                    .Select(x => {
                        if (!arrivals.TryGetValue(x.Tag, out var times)) return $"{x.Name,-10} {State(x.Tag, false)}";
                        Trim(times, now);
                        bool valid = latest[x.Tag].Packet.Value switch
                        {
                            Vehicle v => v.Mask > 0, Position p => p.Valid, Gps g => g.Valid,
                            Engine e => e.Valid, Lean l => l.Mode is >= 1 and <= 3, _ => true
                        };
                        string status = State(x.Tag, valid, x.Tag is 8 or 12 ? 1000 : 2000);
                        return $"{x.Name,-10} {status,-11} {times.Count,3} Hz    {now - latest[x.Tag].Arrived,5} ms ago";
                    }));
                if (imuInterval > 0 && Get<Imu>(2, now, 2000) != null)
                    rates += $"\nIMU packet interval  {imuInterval} ms";
                if (lean != null)
                    rates += lean.Mode is >= 1 and <= 3 ?
                        $"\nRoll {lean.Roll/100.0:+0.0;-0.0;0.0}°   Pitch {lean.Pitch/100.0:+0.0;-0.0;0.0}°   ·   {Protocol.Mode(lean.Mode)}" :
                        $"\n{Protocol.Mode(lean.Mode)}";
                summary = metrics.Summary;
            }
            return new(position, lean, Get<Engine>(8, now, 1000), vehicle, Get<Battery>(10, now, 2000),
                Get<Imu>(2, now, 2000), Get<Gps>(5, now, 2000), Get<Calibration>(6, now),
                Get<GyroCalibration>(9, now), Get<Foc>(11, now), health, rates, summary,
                TimeSpan.FromMilliseconds(capture == null ? 0 : now - started));
        }
    }
}
