using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Ports;
using System.Text;

namespace Mt07Hil;

internal sealed record HelloMessage(uint Bitrate, bool NoAck, uint HeartbeatMs);
internal sealed record FrameCounts(uint Sent, uint Failed, uint Skipped);
internal sealed record HilStatus(uint Uptime, uint Sequence, uint State, uint Mask,
    uint BusState, uint BusErrors, uint Tec, uint Rec, FrameCounts[] Frames)
{
    public string? AppliedBody { get; init; }
    public long ReceivedTick { get; init; }
    public static HilStatus? Parse(string[] tokens)
    {
        if (tokens.Length != 36 || tokens[0] != "STAT") return null;
        var values = new uint[35];
        for (int i = 0; i < values.Length; i++)
            if (!uint.TryParse(tokens[i + 1], NumberStyles.None, CultureInfo.InvariantCulture, out values[i]))
                return null;
        var frames = new FrameCounts[9];
        for (int i = 0; i < frames.Length; i++)
            frames[i] = new FrameCounts(values[8 + 3 * i], values[9 + 3 * i], values[10 + 3 * i]);
        return new HilStatus(values[0], values[1], values[2], values[3], values[4], values[5], values[6], values[7], frames);
    }
}

/** Owns the serial port on one worker thread. UI updates only replace the latest command. */
internal sealed class SerialConnection(string portName)
{
    private readonly CancellationTokenSource cancellation = new();
    private string? body;
    private int stopRequested;
    private Task? worker;
    public event Action<HelloMessage>? Connected;
    public event Action<HilStatus>? Status;
    public event Action<string>? Message;
    public event Action<string>? Closed;

    public void Start() => worker = Task.Run(Run);
    public void SetBody(string? commandBody) => Volatile.Write(ref body, commandBody);
    public void RequestStop() => Interlocked.Exchange(ref stopRequested, 1);
    public async Task CloseAsync()
    {
        cancellation.Cancel();
        if (worker != null) await worker;
    }

    private void Run()
    {
        string closeReason = "Disconnected";
        bool ready = false;
        using var port = new SerialPort(portName, 115200, Parity.None, 8, StopBits.One)
        {
            Encoding = Encoding.ASCII,
            NewLine = "\n",
            ReadTimeout = 200,
            WriteTimeout = 250,
            DtrEnable = true,
        };
        try
        {
            port.Open();
            var clock = Stopwatch.StartNew();
            long lastHello = -1000, lastSend = -1000, lastStatus = 0;
            string? lastBody = null;
            uint sequence = 0;
            var commands = new Dictionary<uint, string>();
            var order = new Queue<uint>();
            var line = new StringBuilder();
            bool discard = false;
            while (!cancellation.IsCancellationRequested)
            {
                long now = clock.ElapsedMilliseconds;
                if (!ready)
                {
                    if (now >= 10000) throw new IOException("No TurnScope Lab reply. Check the selected COM port and firmware.");
                    if (now - lastHello >= 500)
                    {
                        port.WriteLine("HELLO");
                        lastHello = now;
                    }
                }
                else
                {
                    if (now - lastStatus > 3000) throw new IOException("No status from the simulator.");
                    if (Interlocked.Exchange(ref stopRequested, 0) != 0)
                    {
                        port.WriteLine("STOP");
                        lastBody = null;
                    }
                    string? nextBody = Volatile.Read(ref body);
                    if (nextBody != null && now - lastSend >= 50 &&
                        (nextBody != lastBody || now - lastSend >= 200))
                    {
                        port.WriteLine($"SET {++sequence} {nextBody}");
                        commands[sequence] = nextBody;
                        order.Enqueue(sequence);
                        if (order.Count > 64) commands.Remove(order.Dequeue());
                        lastBody = nextBody;
                        lastSend = now;
                    }
                }
                foreach (char c in port.ReadExisting())
                {
                    if (c == '\r') continue;
                    if (c != '\n')
                    {
                        if (!discard && line.Length < 1024) line.Append(c);
                        else discard = true;
                        continue;
                    }
                    if (!discard)
                    {
                        string response = line.ToString();
                        string[] tokens = response.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                        if (tokens.Length == 6 && tokens[0] == "HELLO" && tokens[1] == "MT07-HIL" && tokens[2] == "1" &&
                            uint.TryParse(tokens[3], out uint bitrate) && uint.TryParse(tokens[4], out uint ack) &&
                            uint.TryParse(tokens[5], out uint heartbeat))
                        {
                            if (!ready)
                            {
                                ready = true;
                                lastStatus = now;
                                Connected?.Invoke(new HelloMessage(bitrate, ack != 0, heartbeat));
                            }
                        }
                        else if (ready && HilStatus.Parse(tokens) is { } status)
                        {
                            lastStatus = now;
                            commands.TryGetValue(status.Sequence, out string? applied);
                            Status?.Invoke(status with { AppliedBody = applied, ReceivedTick = Stopwatch.GetTimestamp() });
                        }
                        else if (ready && (response.StartsWith("ERR ", StringComparison.Ordinal) || response == "STOPPED"))
                            Message?.Invoke(response);
                    }
                    line.Clear();
                    discard = false;
                }
                Thread.Sleep(10);
            }
        }
        catch (Exception error) { closeReason = error.Message; }
        finally
        {
            if (ready && port.IsOpen)
            {
                try { port.WriteLine("STOP"); }
                catch { /* The firmware also stops on a missed heartbeat. */ }
            }
            try { port.Close(); } catch { }
            Closed?.Invoke(closeReason);
        }
    }
}
