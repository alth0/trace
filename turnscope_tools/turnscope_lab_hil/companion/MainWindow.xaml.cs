using System.IO.Ports;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;

namespace Mt07Hil;

public partial class MainWindow : Window
{
    private readonly HilModel model = new();
    private readonly DispatcherTimer timer;
    private readonly DispatcherTimer crank;
    private SerialConnection? connection;
    private HilStatus? previous;
    private bool ready, running, closing;
    private readonly string[] gears = ["N (0)", "1", "2", "3", "4", "5", "6", "Between (7)"];
    private readonly int[] neutral = [0, 0x60, 0x70];
    private double measuredRate;
    private ValidationWindow? validation;
    private StreetWindow? street;
    private string? automaticBody;
    internal bool SerialReady => ready;
    internal bool ManualRunning => running && automaticBody == null;
    internal HilStatus? LatestStatus => previous;
    internal HelloMessage? Hello { get; private set; }
    internal bool Generating => ready && running;
    internal Observation? ReceiverSnapshot => validation?.ReceiverReady == true ? validation.Snapshot() : null;

    internal ExpectedCan? StreetPreview()
    {
        try { return ExpectedCan.FromBody(automaticBody ?? ManualCommand(true)); }
        catch (FormatException) { return null; }
    }

    private void Street_Click(object sender, RoutedEventArgs e)
    {
        if (street != null) { street.Activate(); return; }
        street = new StreetWindow(this) { Owner = this };
        street.Closed += (_, _) => street = null;
        street.Show();
    }

    private void Validation_Click(object sender, RoutedEventArgs e) => OpenValidation();

    internal void OpenValidation()
    {
        if (validation != null) { validation.Activate(); return; }
        validation = new ValidationWindow(this) { Owner = this };
        validation.Closed += (_, _) => validation = null;
        validation.Show();
    }

    internal void ApplyTestCommand(string body)
    {
        if (!ready) throw new InvalidOperationException("Connect the HiL serial port first.");
        crank.Stop();
        automaticBody = body;
        ManualControls.IsEnabled = false;
        running = true;
        RefreshCommand();
    }

    internal void FinishTest()
    {
        if (automaticBody == null) return;
        StopTransmission();
        RefreshCommand();
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    internal static void ApplyDarkTitle(Window window)
    {
        int enabled = 1;
        var handle = new WindowInteropHelper(window).Handle;
        if (DwmSetWindowAttribute(handle, 20, ref enabled, sizeof(int)) != 0)
            DwmSetWindowAttribute(handle, 19, ref enabled, sizeof(int));
    }

    public MainWindow()
    {
        InitializeComponent();
        DataContext = model;
        Gear.ItemsSource = EcuGear.ItemsSource = gears;
        Pwr.ItemsSource = DashPwr.ItemsSource = new[] { 1, 2 };
        Tcs.ItemsSource = new[] { 0, 1, 2 };
        Neutral.ItemsSource = new[] { "In gear (00)", "N (60)", "N (70)" };
        SetSelections();
        SourceInitialized += (_, _) => ApplyDarkTitle(this);
        crank = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
        crank.Tick += (_, _) =>
        {
            crank.Stop();
            Starter.IsChecked = false;
            FirstStart.IsChecked = true;
            RefreshCommand();
        };
        timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(50) };
        timer.Tick += (_, _) => RefreshCommand();
        timer.Start();
        RefreshPorts();
    }

    private void SetSelections()
    {
        Gear.SelectedIndex = EcuGear.SelectedIndex = 0;
        Pwr.SelectedIndex = DashPwr.SelectedIndex = 1;
        Tcs.SelectedIndex = 2;
        Neutral.SelectedIndex = 1;
        Starter.IsChecked = FirstStart.IsChecked = false;
    }
    private void RefreshPorts()
    {
        try
        {
            string? old = Ports.SelectedItem as string;
            string[] ports = SerialPort.GetPortNames().Order().ToArray();
            Ports.ItemsSource = ports;
            Ports.SelectedItem = old != null && ports.Contains(old) ? old : ports.FirstOrDefault();
        }
        catch (Exception error) { LinkStatus.Text = error.Message; }
    }
    private void Refresh_Click(object sender, RoutedEventArgs e) => RefreshPorts();
    private async void Connect_Click(object sender, RoutedEventArgs e)
    {
        if (connection != null)
        {
            await Disconnect();
            return;
        }
        if (Ports.SelectedItem is not string port)
        {
            LinkStatus.Text = "Select the simulator COM port.";
            return;
        }
        running = ready = false;
        previous = null;
        measuredRate = 0;
        var link = new SerialConnection(port);
        connection = link;
        link.Connected += hello => _ = Dispatcher.BeginInvoke(new Action(() =>
        {
            if (!ReferenceEquals(connection, link)) return;
            Hello = hello;
            ready = true;
            LinkStatus.Text = $"Connected · {port}";
            FirmwareStatus.Text = $"ESP32-S3 · {hello.Bitrate} kbit/s · {(hello.NoAck ? "No-ACK" : "Normal ACK")} · watchdog {hello.HeartbeatMs} ms";
            ConnectButton.Content = "Disconnect";
            RefreshCommand();
        }));
        link.Status += status => _ = Dispatcher.BeginInvoke(new Action(() =>
        {
            if (ReferenceEquals(connection, link)) DisplayStatus(status);
        }));
        link.Message += message => _ = Dispatcher.BeginInvoke(new Action(() =>
        {
            if (ReferenceEquals(connection, link)) CommandStatus.Text = message;
        }));
        link.Closed += reason => _ = Dispatcher.BeginInvoke(new Action(() =>
        {
            if (ReferenceEquals(connection, link)) SetDisconnected(reason);
        }));
        LinkStatus.Text = $"Opening {port}…";
        FirmwareStatus.Text = "Waiting for TurnScope Lab discovery.";
        ConnectButton.Content = "Cancel";
        Ports.IsEnabled = false;
        link.Start();
    }

    private async Task Disconnect()
    {
        StopTransmission();
        var link = connection;
        connection = null;
        Hello = null;
        if (link != null) await link.CloseAsync();
        SetDisconnected("Disconnected");
    }
    private void SetDisconnected(string status)
    {
        validation?.CancelRun();
        automaticBody = null;
        ManualControls.IsEnabled = true;
        connection = null;
        Hello = null;
        ready = running = false;
        previous = null;
        measuredRate = 0;
        ConnectButton.Content = "Connect";
        Ports.IsEnabled = true;
        LinkStatus.Text = status;
        FirmwareStatus.Text = "Connect the HiL board over USB serial.";
        BusStatus.Text = "–";
        ErrorStatus.Text = "TEC – · REC –";
        RunStatus.Text = "Idle";
        CommandStatus.Text = "Waiting for serial connection";
        foreach (var frame in model.Frames) { frame.Measured = "–"; frame.Dropped = "0"; }
        RefreshCommand();
    }

    private string ManualCommand(bool run) => model.CommandBody(run, Gear.SelectedIndex, EcuGear.SelectedIndex,
        Tcs.SelectedIndex, Pwr.SelectedIndex + 1, DashPwr.SelectedIndex + 1, Starter.IsChecked == true,
        FirstStart.IsChecked == true, neutral[Math.Max(0, Neutral.SelectedIndex)]);

    private void RefreshCommand()
    {
        if (automaticBody != null)
        {
            connection?.SetBody(automaticBody);
            StartButton.IsEnabled = false;
            StopButton.IsEnabled = ready;
            ValidationStatus.Visibility = Visibility.Collapsed;
            int mask = ExpectedCan.FromBody(automaticBody).FrameMask;
            RateStatus.Text = $"{measuredRate:F0} / {model.Frames.Where((_, i) => (mask & (1 << i)) != 0).Sum(f => f.Hz)} frames/s";
            return;
        }
        try
        {
            string body = ManualCommand(running);
            connection?.SetBody(body);
            ValidationStatus.Visibility = Visibility.Collapsed;
            StartButton.IsEnabled = ready && !running && model.TargetRate > 0;
            StopButton.IsEnabled = ready && running;
        }
        catch (FormatException error)
        {
            connection?.SetBody(null);
            if (running) StopTransmission();
            ValidationStatus.Text = error.Message;
            ValidationStatus.Visibility = Visibility.Visible;
            StartButton.IsEnabled = false;
            StopButton.IsEnabled = false;
        }
        RateStatus.Text = $"{measuredRate:F0} / {model.TargetRate} frames/s";
    }
    private void Start_Click(object sender, RoutedEventArgs e)
    {
        if (!ready) return;
        running = true;
        RefreshCommand();
    }
    private void Stop_Click(object sender, RoutedEventArgs e) => StopTransmission();
    private void StopTransmission()
    {
        validation?.CancelRun();
        automaticBody = null;
        ManualControls.IsEnabled = true;
        running = false;
        crank.Stop();
        Starter.IsChecked = false;
        // Clear an old RUN command before the worker processes STOP.
        connection?.SetBody(null);
        connection?.RequestStop();
    }
    private void Reset_Click(object sender, RoutedEventArgs e)
    {
        StopTransmission();
        model.Reset();
        SetSelections();
        RefreshCommand();
    }
    private void Crank_Click(object sender, RoutedEventArgs e)
    {
        Starter.IsChecked = true;
        crank.Stop();
        crank.Start();
        RefreshCommand();
    }

    private void DisplayStatus(HilStatus status)
    {
        if (previous != null)
        {
            double elapsed = unchecked(status.Uptime - previous.Uptime) / 1000.0;
            if (elapsed is > 0 and < 5)
            {
                measuredRate = 0;
                for (int i = 0; i < model.Frames.Length; i++)
                {
                    uint count = unchecked(status.Frames[i].Sent - previous.Frames[i].Sent);
                    double rate = count / elapsed;
                    model.Frames[i].Measured = $"{rate:F1}";
                    measuredRate += rate;
                }
            }
        }
        previous = status;
        for (int i = 0; i < model.Frames.Length; i++)
            model.Frames[i].Dropped = ((ulong)status.Frames[i].Failed + status.Frames[i].Skipped).ToString("N0");
        RunStatus.Text = status.State switch { 0 => "Idle", 1 => "Transmitting", 2 => "Watchdog expired", 3 => "Bus off", _ => "Unknown" };
        BusStatus.Text = status.BusState switch { 0 => "Error active", 1 => "Error warning", 2 => "Error passive", 3 => "Bus off", _ => "Unknown" };
        ErrorStatus.Text = $"TEC {status.Tec} · REC {status.Rec} · errors {status.BusErrors:N0}";
        CommandStatus.Text = $"Applied sequence {status.Sequence} · enabled mask 0x{status.Mask:X3}";
        if (running && (status.State is 2 or 3 || status.BusState == 3))
        {
            StopTransmission();
            CommandStatus.Text = status.BusState == 3 ? "Bus off. Check wiring and reset the HiL board." : "Watchdog expired. Start again.";
        }
    }

    protected override async void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        if (!closing)
        {
            e.Cancel = true;
            closing = true;
            timer.Stop();
            crank.Stop();
            await Disconnect();
            _ = Dispatcher.BeginInvoke(new Action(Close));
        }
        base.OnClosing(e);
    }
}
