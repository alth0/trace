using System.Windows;
using System.Collections.Concurrent;

namespace Mt07;

public partial class App : Application
{
    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        if (e.Args.Length == 2 && e.Args[0] == "--ble-probe" &&
            Enum.TryParse<Source>(e.Args[1], true, out var source))
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            using var link = new BleLink();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(90));
            var packets = new ConcurrentDictionary<byte, int>();
            link.Received += (tag, value) =>
            {
                if (Protocol.Decode(tag, value) != null)
                    packets.AddOrUpdate(tag, 1, (_, count) => count + 1);
            };
            try
            {
                await link.ConnectAsync(source, _ => { }, timeout.Token);
                await Task.Delay(3500);
                BleDiagnostics.Log("Probe packet counts: " + string.Join(", ", packets.OrderBy(p => p.Key).Select(p => $"{p.Key:X2}={p.Value}")));
                // GNSS notifications depend on the receiver delivering samples.
                // A missing receiver or fix must not invalidate the BLE link test.
                Shutdown(link.Ready && packets.ContainsKey(2) &&
                    (source != Source.Telemetry || packets.ContainsKey(4)) ? 0 : 2);
            }
            catch (Exception error)
            {
                BleDiagnostics.Log("Probe failed: " + error);
                Shutdown(1);
            }
            return;
        }
        if (e.Args.Contains("--self-test"))
        {
            try { SelfTest.Run(); Shutdown(0); }
            catch (Exception error)
            {
                System.IO.File.WriteAllText(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "mt07-self-test-error.txt"), error.ToString());
                Shutdown(1);
            }
            return;
        }
        MainWindow = new MainWindow();
        MainWindow.Show();
    }
}
