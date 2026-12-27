using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using Microsoft.Win32;
using Mt07;

namespace Mt07Hil;

public partial class ValidationWindow : Window
{
    private sealed record StepView(int Index, string Name, string Detail, string Result);
    private readonly MainWindow bench;
    private readonly DispatcherTimer timer;
    private readonly ObservableCollection<CanScenario> scenarios = new(CanScenario.BuiltIns());
    private readonly ObservableCollection<StepView> stepViews = [];
    private readonly object observationGate = new();
    private Observation observation = Observation.Empty;
    private BleLink? ble;
    private CancellationTokenSource? connecting;
    private CancellationTokenSource? running;
    private ValidationReport? report;
    private bool closed;
    private bool review;

    public ValidationWindow(MainWindow bench)
    {
        this.bench = bench;
        InitializeComponent();
        ScenarioPicker.ItemsSource = scenarios;
        StepsList.ItemsSource = stepViews;
        ScenarioPicker.SelectedIndex = 0;
        var baseline = ExpectedCan.FromBody(scenarios[0].Steps[0].CommandBody());
        ChecksList.ItemsSource = TelemetryComparison.Compare(baseline, Observation.Empty, Stopwatch.GetTimestamp())
            .Select(c => c with { Expected = "–", Received = "–", Result = "WAIT" }).ToArray();
        timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(200) };
        timer.Tick += (_, _) => RefreshLive();
        timer.Start();
        RefreshLive();
    }

    internal bool ReceiverReady => connecting == null && ble?.Ready == true && ble.Has(8) && ble.Has(12);
    internal Observation Snapshot()
    {
        lock (observationGate) return observation;
    }

    private void Received(BleLink link, byte tag, byte[] payload)
    {
        if (tag is not (8 or 12) || !ReferenceEquals(ble, link)) return;
        object? value = Protocol.Decode(tag, payload)?.Value;
        long tick = Stopwatch.GetTimestamp();
        lock (observationGate)
        {
            if (!ReferenceEquals(ble, link)) return;
            if (value is Engine engine) observation = observation with { Engine = engine, EngineTick = tick };
            else if (value is Vehicle vehicle) observation = observation with { Vehicle = vehicle, VehicleTick = tick };
        }
    }

    private async void Ble_Click(object sender, RoutedEventArgs e)
    {
        if (connecting != null) { connecting.Cancel(); return; }
        if (ble != null) { DisconnectBle("Disconnected"); return; }
        var link = new BleLink();
        var cancellation = new CancellationTokenSource();
        connecting = cancellation;
        lock (observationGate) { ble = link; observation = Observation.Empty; }
        link.Received += (tag, data) => Received(link, tag, data);
        link.Disconnected += () => Dispatcher.BeginInvoke(new Action(() =>
        {
            if (ReferenceEquals(ble, link)) DisconnectBle("BLE disconnected");
        }));
        BleButton.Content = "Cancel connection";
        BleState.Text = "Connecting…";
        try
        {
            await link.ConnectAsync(Source.Telemetry, phase => Dispatcher.BeginInvoke(new Action(() =>
            {
                if (!closed && ReferenceEquals(ble, link)) BleState.Text = phase;
            })), cancellation.Token);
            cancellation.Token.ThrowIfCancellationRequested();
            if (!link.Ready || !link.Has(8) || !link.Has(12))
                throw new IOException("The receiver must expose both engine and extended vehicle CAN notifications.");
            BleState.Text = "Connected · TurnScope-Core";
            BleButton.Content = "Disconnect BLE";
        }
        catch (OperationCanceledException) { DisconnectBle("Connection cancelled"); }
        catch (Exception error) { DisconnectBle(error.Message); }
        finally
        {
            connecting = null;
            cancellation.Dispose();
            if (closed) DisconnectBle("Closed");
            else RefreshLive();
        }
    }

    private void DisconnectBle(string reason)
    {
        CancelRun();
        BleLink? link;
        lock (observationGate)
        {
            link = ble;
            ble = null;
            observation = Observation.Empty;
        }
        link?.Dispose();
        BleState.Text = reason;
        BleButton.Content = "Connect telemetry BLE";
        PacketState.Text = "Waiting for CAN notifications";
    }

    private void RefreshLive()
    {
        if (closed) return;
        HilStatus? status = bench.LatestStatus;
        SerialState.Text = bench.SerialReady ? "Connected" : "Disconnected";
        HelloMessage? hello = bench.Hello;
        if (bench.SerialReady && hello != null)
        {
            string bus = status == null ? "Waiting for controller status" : $"TEC {status.Tec} · REC {status.Rec} · errors {status.BusErrors}";
            CanState.Text = $"{hello.Bitrate} kbit/s · {(hello.NoAck ? "No-ACK" : "Normal ACK")}\n{bus}";
            if (status is { State: 1, AppliedBody: not null })
                CanState.Text += $"\nNominal load ≥ {TelemetryComparison.MinimumBusLoad(status.AppliedBody, hello.Bitrate):0.0}%";
        }
        else CanState.Text = "Connect the generator in the main window.";

        Observation current = Snapshot();
        long now = Stopwatch.GetTimestamp();
        string Age(long tick) => tick == 0 ? "–" : $"{Stopwatch.GetElapsedTime(tick, now).TotalMilliseconds:F0} ms ago";
        if (ReceiverReady) PacketState.Text = $"Engine: {Age(current.EngineTick)}\nVehicle: {Age(current.VehicleTick)}";
        RunButton.IsEnabled = running == null && bench.SerialReady && ReceiverReady && ScenarioPicker.SelectedItem is CanScenario;
        CancelButton.IsEnabled = running != null;
        if (bench.ManualRunning) review = false;
        if (status?.AppliedBody != null && ReceiverReady && (!review || running != null))
        {
            var expected = ExpectedCan.FromBody(status.AppliedBody) with { Running = status.State == 1 };
            ChecksList.ItemsSource = TelemetryComparison.Compare(expected, current, now);
        }
    }

    private void Scenario_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (ScenarioPicker.SelectedItem is not CanScenario scenario) return;
        stepViews.Clear();
        for (int i = 0; i < scenario.Steps.Length; i++)
        {
            var step = scenario.Steps[i];
            stepViews.Add(new(i, step.Name, $"{step.HoldMs / 1000.0:0.0}s hold · mask 0x{step.FrameMask:X3}", "Pending"));
        }
        ScenarioSummary.Text = $"{scenario.Steps.Length} steps · {scenario.Steps.Sum(s => s.HoldMs) / 1000.0:0}s settling time plus serial confirmation";
        RunProgress.Maximum = scenario.Steps.Length;
        RunProgress.Value = 0;
        report = null;
        review = false;
        ExportButton.IsEnabled = false;
        RunResult.Text = "Ready for test";
    }

    private void Load_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "HiL scenarios (*.json)|*.json" };
        if (dialog.ShowDialog(this) != true) return;
        try
        {
            var scenario = CanScenario.Read(dialog.FileName);
            scenarios.Add(scenario);
            ScenarioPicker.SelectedItem = scenario;
            TestDetail.Text = "Scenario loaded.";
        }
        catch (Exception error) { TestDetail.Text = error.Message; }
    }

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (ScenarioPicker.SelectedItem is not CanScenario scenario) return;
        var dialog = new SaveFileDialog { Filter = "HiL scenarios (*.json)|*.json", FileName = "hil-scenario.json" };
        if (dialog.ShowDialog(this) != true) return;
        try { scenario.Write(dialog.FileName); TestDetail.Text = "Scenario saved. Edit the JSON to customize operating points and masks."; }
        catch (Exception error) { TestDetail.Text = error.Message; }
    }

    internal void CancelRun() => running?.Cancel();
    private void Cancel_Click(object sender, RoutedEventArgs e) => CancelRun();

    private void CheckLinks(CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (!bench.SerialReady) throw new IOException("Serial generator disconnected.");
        if (!ReceiverReady) throw new IOException("Telemetry BLE receiver disconnected.");
        if (bench.LatestStatus?.BusState == 3) throw new IOException("HiL controller entered bus-off.");
    }

    private async Task<HilStatus> WaitApplied(string body, long after, CancellationToken token)
    {
        long start = Stopwatch.GetTimestamp();
        while (Stopwatch.GetElapsedTime(start).TotalSeconds < 3)
        {
            CheckLinks(token);
            var status = bench.LatestStatus;
            if (status != null && status.ReceivedTick >= after && status.AppliedBody == body && status.State == 1)
                return status;
            await Task.Delay(50, token);
        }
        throw new IOException("Timed out waiting for the generator to apply the serial command.");
    }

    private async void Run_Click(object sender, RoutedEventArgs e)
    {
        if (running != null || !bench.SerialReady || !ReceiverReady || ScenarioPicker.SelectedItem is not CanScenario scenario) return;
        try { scenario.Validate(); }
        catch (FormatException error) { TestDetail.Text = error.Message; return; }
        var cancellation = new CancellationTokenSource();
        running = cancellation;
        var token = cancellation.Token;
        var started = DateTimeOffset.UtcNow;
        HelloMessage? hello = bench.Hello;
        var results = new List<StepResult>();
        string verdict = "ABORTED", detail = "";
        report = null;
        review = false;
        ScenarioPicker.IsEnabled = LoadButton.IsEnabled = SaveButton.IsEnabled = ExportButton.IsEnabled = false;
        RunButton.IsEnabled = false;
        CancelButton.IsEnabled = true;
        RunResult.Text = "Running";
        RunProgress.Value = 0;
        foreach (var row in stepViews.ToArray()) stepViews[row.Index] = row with { Result = "Pending" };
        try
        {
            for (int index = 0; index < scenario.Steps.Length; index++)
            {
                CheckLinks(token);
                var step = scenario.Steps[index];
                string body = step.CommandBody();
                var expected = ExpectedCan.FromBody(body);
                Observation before = Snapshot();
                long commandTick = Stopwatch.GetTimestamp();
                stepViews[index] = stepViews[index] with { Result = "Running" };
                ProgressState.Text = $"Step {index + 1} of {scenario.Steps.Length} · {step.Name}";
                bench.ApplyTestCommand(body);
                var applied = await WaitApplied(body, commandTick, token);
                // Allow the controller's previous queued frames to finish and
                // take a fresh counter baseline after the new mask is applied.
                await Task.Delay(150, token);
                var first = await WaitApplied(body, Stopwatch.GetTimestamp(), token);
                await Task.Delay(step.HoldMs, token);
                // Invalid engine packets are sent once on a timeout transition.
                // If already invalid, the stored invalid packet remains valid evidence.
                long engineMinimum = expected.Enabled(0) ? applied.ReceivedTick : before.Engine?.Valid == false ? 0 : commandTick;
                var checks = new List<ValidationCheck>();
                var vehicleTicks = new HashSet<long>();
                var engineTicks = new HashSet<long>();
                for (int sample = 0; sample < 3; sample++)
                {
                    CheckLinks(token);
                    Observation observed = Snapshot();
                    var comparison = TelemetryComparison.Compare(expected, observed, Stopwatch.GetTimestamp(), applied.ReceivedTick, engineMinimum);
                    if (sample == 0) checks.AddRange(comparison);
                    else for (int i = 0; i < checks.Count; i++) if (checks[i].Passed && !comparison[i].Passed) checks[i] = comparison[i];
                    if (observed.VehicleTick >= applied.ReceivedTick) vehicleTicks.Add(observed.VehicleTick);
                    if (observed.EngineTick >= applied.ReceivedTick) engineTicks.Add(observed.EngineTick);
                    if (sample < 2) await Task.Delay(150, token);
                }
                checks.Add(new("BLE vehicle updates", "At least 2 samples", vehicleTicks.Count.ToString(CultureInfo.InvariantCulture), vehicleTicks.Count >= 2 ? "PASS" : "FAIL"));
                if (expected.Enabled(0)) checks.Add(new("BLE engine updates", "At least 2 samples", engineTicks.Count.ToString(CultureInfo.InvariantCulture), engineTicks.Count >= 2 ? "PASS" : "FAIL"));
                var last = await WaitApplied(body, Stopwatch.GetTimestamp(), token);
                long now = Stopwatch.GetTimestamp();
                checks.AddRange(TelemetryComparison.TransmissionChecks(expected, first, last));
                var result = new StepResult(step.Name, step.FrameMask, Stopwatch.GetElapsedTime(commandTick, now).TotalMilliseconds, checks.ToArray());
                results.Add(result);
                stepViews[index] = stepViews[index] with
                {
                    Result = result.Passed ? "PASS" : "FAIL",
                    Detail = $"{checks.Count(c => c.Passed)}/{checks.Count} checks · {(int)result.ElapsedMs} ms · mask 0x{step.FrameMask:X3}"
                };
                ChecksList.ItemsSource = checks;
                RunProgress.Value = index + 1;
            }
            verdict = results.All(r => r.Passed) ? "PASS" : "FAIL";
            detail = $"{results.Count(r => r.Passed)} of {scenario.Steps.Length} steps passed.";
        }
        catch (OperationCanceledException) { detail = "Test cancelled or a connection was lost."; }
        catch (Exception error) { detail = error.Message; }
        finally
        {
            running = null;
            cancellation.Dispose();
            bench.FinishTest();
            report = new(scenario.Name, started, DateTimeOffset.UtcNow, verdict, detail, hello?.Bitrate ?? 0, hello?.NoAck ?? true, results.ToArray());
            review = true;
            if (!closed)
            {
                for (int i = 0; i < stepViews.Count; i++)
                    if (stepViews[i].Result == "Running") stepViews[i] = stepViews[i] with { Result = "Aborted" };
                RunResult.Text = verdict;
                ProgressState.Text = detail;
                TestDetail.Text = "Select a completed operating point to inspect its checks, or export the report.";
                ChecksList.ItemsSource = results.LastOrDefault()?.Checks;
                ScenarioPicker.IsEnabled = LoadButton.IsEnabled = SaveButton.IsEnabled = ExportButton.IsEnabled = true;
                RefreshLive();
            }
        }
    }

    private void Step_Click(object sender, MouseButtonEventArgs e)
    {
        if (running != null || report == null || sender is not FrameworkElement { DataContext: StepView row } || row.Index >= report.Steps.Length) return;
        review = true;
        ChecksList.ItemsSource = report.Steps[row.Index].Checks;
        TestDetail.Text = report.Steps[row.Index].Name;
    }

    private void Export_Click(object sender, RoutedEventArgs e)
    {
        if (report == null) return;
        var dialog = new SaveFileDialog { Filter = "JSON report (*.json)|*.json|CSV checks (*.csv)|*.csv", FileName = $"hil-validation-{DateTime.Now:yyyyMMdd-HHmmss}" };
        if (dialog.ShowDialog(this) != true) return;
        try
        {
            if (Path.GetExtension(dialog.FileName).Equals(".csv", StringComparison.OrdinalIgnoreCase))
            {
                static string Quote(string value) => "\"" + value.Replace("\"", "\"\"") + "\"";
                var lines = new List<string> { "scenario,overall,detail,step,frame_mask,signal,expected,received,result" };
                foreach (var step in report.Steps)
                    foreach (var check in step.Checks)
                        lines.Add(string.Join(",", new[] { report.Scenario, report.Result, report.Detail, step.Name,
                            step.FrameMask.ToString(CultureInfo.InvariantCulture), check.Signal, check.Expected, check.Received, check.Result }.Select(Quote)));
                if (report.Steps.Length == 0) lines.Add(string.Join(",", new[] { report.Scenario, report.Result, report.Detail, "", "", "", "", "", "" }.Select(Quote)));
                File.WriteAllLines(dialog.FileName, lines);
            }
            else File.WriteAllText(dialog.FileName, JsonSerializer.Serialize(report, CanScenario.JsonOptions));
            TestDetail.Text = "Report exported.";
        }
        catch (Exception error) { TestDetail.Text = error.Message; }
    }

    protected override void OnClosed(EventArgs e)
    {
        closed = true;
        timer.Stop();
        if (running != null) { CancelRun(); bench.FinishTest(); }
        if (connecting != null) connecting.Cancel();
        else DisconnectBle("Closed");
        base.OnClosed(e);
    }
}
