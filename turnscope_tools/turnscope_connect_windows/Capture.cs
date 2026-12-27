using System.Collections.Concurrent;
using System.IO;
using System.Text;

namespace Mt07;

internal sealed class Capture : IDisposable
{
    private readonly BlockingCollection<(Packet? Packet, byte[]? Can, bool Marked)> queue = new(16384);
    private readonly Task worker;
    private readonly bool binary;
    private bool markPending, hasMark;
    private uint latestTimestamp;
    private long latestElapsed, markStart, markEnd;
    private bool hasTimestamp;
    private int count;
    private long canCount, canDrops;
    private string? failure;
    public string Path { get; }
    public string? CanPath { get; }
    public int Count => Volatile.Read(ref count);
    public long CanCount => Interlocked.Read(ref canCount);
    public long CanDrops => Interlocked.Read(ref canDrops);
    public string? Failure => Volatile.Read(ref failure);
    public static string DirectoryPath => System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "MT07", "Recordings");

    public Capture(Source source, bool can, Packet? calibration, string? directory = null)
    {
        directory ??= DirectoryPath;
        Directory.CreateDirectory(directory);
        binary = source != Source.Simulator;
        string prefix = source switch { Source.Telemetry => "turnscope-", Source.BleTest => "turnscope-bletest-", _ => "turnscope-simulator-" };
        string stem = System.IO.Path.Combine(directory, prefix + DateTime.Now.ToString("yyyyMMdd-HHmmss-fff"));
        Path = stem + (binary ? ".mt07" : ".csv");
        CanPath = can ? stem + "-gvret.csv" : null;
        var file = new FileStream(Path, FileMode.CreateNew, FileAccess.Write, FileShare.Read, 65536);
        StreamWriter? canWriter = null;
        try
        {
            if (CanPath != null)
            {
                canWriter = new StreamWriter(new FileStream(CanPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read), new UTF8Encoding(false));
                canWriter.WriteLine(Protocol.CanHeader);
                canWriter.Flush();
            }
            if (binary) file.Write(Protocol.Header);
            else file.Write(Encoding.UTF8.GetBytes(Protocol.CsvHeader + "\r\n"));
            file.Flush();
            if (binary && calibration != null) queue.Add((calibration, null, false));
            worker = Task.Run(() => Write(file, canWriter));
        }
        catch { canWriter?.Dispose(); file.Dispose(); throw; }
    }

    // Called under the session lock, so the marker and packet order remain consistent.
    public void Mark() => markPending = true;
    public void Append(Packet packet)
    {
        if (!Protocol.Recordable(packet.Tag) || (!binary && packet.Tag is not (2 or 3 or 5))) return;
        int delta = hasTimestamp ? unchecked((int)(packet.Time - latestTimestamp)) : 0;
        long elapsed = latestElapsed + delta;
        if (!hasTimestamp || delta > 0)
        {
            latestTimestamp = packet.Time;
            latestElapsed = elapsed;
            hasTimestamp = true;
        }
        if (markPending)
        {
            long end = elapsed + 100;
            if (!hasMark || elapsed >= markEnd || end <= markStart)
            {
                markStart = elapsed;
                markEnd = end;
            }
            else
            {
                markStart = Math.Min(markStart, elapsed);
                markEnd = Math.Max(markEnd, end);
            }
            markPending = false;
            hasMark = true;
        }
        bool marked = hasMark && elapsed >= markStart && elapsed < markEnd;
        Enqueue((packet, null, marked));
    }
    public void AppendCan(byte[] bytes)
    {
        if (CanPath != null) Enqueue((null, bytes, false));
    }
    private void Enqueue((Packet?, byte[]?, bool) item)
    {
        if (Failure != null || queue.IsAddingCompleted) return;
        if (!queue.TryAdd(item)) Volatile.Write(ref failure, "Recording queue full. Recording stopped to avoid silently losing data.");
    }
    private void Write(FileStream file, StreamWriter? can)
    {
        try
        {
            using (file)
            using (can)
            using (var csv = binary ? null : new StreamWriter(file, new UTF8Encoding(false), 65536, true))
            {
                long lastFlush = Environment.TickCount64;
                while (!queue.IsCompleted)
                {
                    if (queue.TryTake(out var item, 500))
                    {
                        if (item.Packet is { } packet)
                        {
                            if (binary)
                            {
                                file.WriteByte((byte)(packet.Tag | (item.Marked ? 128 : 0)));
                                file.Write(packet.Payload);
                            }
                            else if (Protocol.Csv(packet, item.Marked) is { } row) csv!.WriteLine(row);
                            Interlocked.Increment(ref count);
                        }
                        else if (item.Can != null && Protocol.CanRows(item.Can) is { } batch)
                        {
                            foreach (string row in batch.Rows) can?.WriteLine(row);
                            Interlocked.Add(ref canCount, batch.Rows.Length);
                            Interlocked.Exchange(ref canDrops, batch.Drops);
                        }
                        if (Environment.TickCount64 - lastFlush < 500) continue;
                    }
                    csv?.Flush();
                    file.Flush();
                    can?.Flush();
                    lastFlush = Environment.TickCount64;
                }
            }
        }
        catch (Exception error) { Volatile.Write(ref failure, error.Message); }
    }
    public void Dispose()
    {
        queue.CompleteAdding();
        worker.GetAwaiter().GetResult();
        queue.Dispose();
    }
}
