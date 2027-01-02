using System.IO;

namespace Mt07;

internal sealed class ReplayLog
{
    private readonly List<(long Time, Position Data)> positions = [];
    private readonly List<(long Time, Lean Data)> leans = [];
    private readonly List<(long Time, Engine Data)> engines = [];
    private readonly List<(long Time, Vehicle Data)> vehicles = [];
    internal RideMetrics Metrics { get; } = new();
    public string Channels { get; private set; } = "";
    public string Summary => $"{TimeSpan.FromMilliseconds(Duration):hh\\:mm\\:ss}   ·   {Markers.Count} markers   ·   {Channels}" +
        (Partial ? "   ·   Incomplete" : "") + "\n" + Metrics.Summary;
    public bool HasEngine => engines.Count > 0;
    public bool HasVehicle => vehicles.Count > 0;
    private long origin;
    public long Duration { get; private set; }
    public bool Partial { get; private set; }
    public List<long> Markers { get; } = [];
    public Position[] Route { get; private set; } = [];

    public static ReplayLog Read(string path)
    {
        var log = new ReplayLog();
        using var file = new BinaryReader(new BufferedStream(File.OpenRead(path), 65536));
        if (!file.ReadBytes(8).SequenceEqual(Protocol.Header)) throw new IOException("Choose a MotoLog v1 (.mlog) recording.");
        var channels = new SortedSet<byte>();
        long latest = 0;
        uint latestStamp = 0;
        bool initialized = false;
        var marked = new List<long>();
        var unmarked = new List<long>();
        long lastMarked = long.MinValue / 2;
        while (true)
        {
            int raw = file.BaseStream.ReadByte();
            if (raw < 0) break;
            byte tag = (byte)(raw & 127);
            if (!Protocol.Recordable(tag)) throw new IOException($"Unknown recording tag {tag}.");
            byte[] data = file.ReadBytes(Protocol.Size(tag));
            if (data.Length != Protocol.Size(tag)) { log.Partial = true; break; }
            channels.Add(tag);
            bool isMarked = (raw & 128) != 0;
            if (tag == 6 && !isMarked) continue;
            var packet = Protocol.Decode(tag, data)!;
            if (!initialized) { latestStamp = packet.Time; initialized = true; }
            int delta = unchecked((int)(packet.Time - latestStamp));
            long time = latest + delta;
            log.origin = Math.Min(log.origin, time);
            if (delta > 0) { latest = time; latestStamp = packet.Time; }
            log.Metrics.Observe(packet.Value);
            switch (packet.Value)
            {
                case Position value: log.positions.Add((time, value)); break;
                case Lean value: log.leans.Add((time, value)); break;
                case Engine value: log.engines.Add((time, value)); break;
                case Vehicle value: log.vehicles.Add((time, value)); break;
            }
            if (isMarked) { marked.Add(time); lastMarked = Math.Max(lastMarked, time); }
            else if (Math.Abs(time - lastMarked) < 100) unmarked.Add(time);
        }
        if (log.positions.Count == 0 && log.leans.Count == 0) throw new IOException("No lean or GPS position samples were recorded.");
        log.positions.Sort((a, b) => a.Time.CompareTo(b.Time));
        log.leans.Sort((a, b) => a.Time.CompareTo(b.Time));
        log.engines.Sort((a, b) => a.Time.CompareTo(b.Time));
        log.vehicles.Sort((a, b) => a.Time.CompareTo(b.Time));
        log.Channels = string.Join(" / ", channels.Select(t => t switch {
            2 => "IMU", 3 => "Position", 4 => "Attitude", 5 => "GNSS", 6 => "Mount", 8 => "Engine", _ => "CAN" }));
        log.Duration = latest - log.origin;
        marked.Sort();
        unmarked.Sort();
        long previous = long.MinValue / 2;
        int next = 0;
        foreach (long time in marked)
        {
            while (next < unmarked.Count && unmarked[next] <= previous) next++;
            if (time - previous >= 100 || (next < unmarked.Count && unmarked[next] < time))
                log.Markers.Add(time - log.origin);
            previous = time;
        }
        int stride = Math.Max(1, (log.positions.Count + 4095) / 4096);
        var route = new List<Position>();
        long last = long.MinValue / 2;
        bool broken = true;
        for (int i = 0; i < log.positions.Count; i++)
        {
            var sample = log.positions[i];
            if (!sample.Data.Valid || (i > 0 && sample.Time - last > 2000))
            {
                if (!broken) route.Add(sample.Data with { Flags = 0 });
                broken = true;
            }
            if (sample.Data.Valid && (broken || i % stride == 0 || i == log.positions.Count - 1))
            {
                route.Add(sample.Data);
                broken = false;
            }
            last = sample.Time;
        }
        log.Route = route.ToArray();
        return log;
    }

    private static T? At<T>(List<(long Time, T Data)> track, long time, int stale = 2000) where T : class
    {
        int low = 0, high = track.Count;
        while (low < high)
        {
            int mid = low + (high - low) / 2;
            if (track[mid].Time <= time) low = mid + 1;
            else high = mid;
        }
        return low == 0 || time - track[low - 1].Time > stale ? null : track[low - 1].Data;
    }
    public (Position? Position, Lean? Lean, Engine? Engine, Vehicle? Vehicle) Frame(long ms)
    {
        long time = Math.Clamp(ms, 0, Duration) + origin;
        return (At(positions, time), At(leans, time), At(engines, time, 1000), At(vehicles, time, 1000));
    }
}
