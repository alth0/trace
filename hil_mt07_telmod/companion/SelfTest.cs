using System.Windows;

namespace Mt07Hil;

internal static class SelfTest
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidOperationException(message);
    }
    public static void Run()
    {
        var model = new HilModel();
        Check(model.TargetRate == 283, "Nominal rate");
        model.Rpm.Value = 6000;
        model.RearSpeed.Value = 87.5;
        model.FrontSpeed.Value = 80;
        model.Aps.Value = 50;
        string command = model.CommandBody(true, 7, 3, 2, 4, true, true, true, 0x60);
        string[] fields = command.Split(' ');
        Check(fields.Length == 29 && fields[0] == "1" && fields[1] == "511" &&
            fields[2] == "15360" && fields[14] == "8750" && fields[15] == "8000" &&
            fields[16] == "15836" && fields[20] == "7:0000000440003000", "Serial body encoding");
        model.Frames[0].Enabled = false;
        Check(model.TargetRate == 183, "Per-frame enable");
        model.Frames[0].Dlc = 6;
        try
        {
            model.CommandBody(true, 0, 0, 2, 2, false, false, false, 0x60);
            throw new InvalidOperationException("Bad DLC accepted");
        }
        catch (FormatException) { }
        var status = HilStatus.Parse(("STAT 1000 2 1 511 0 0 0 0 " +
            string.Join(" ", Enumerable.Range(0, 9).Select(_ => "100 1 2"))).Split(' '));
        Check(status?.Frames.Length == 9 && status.Frames[0].Sent == 100, "Status parsing");
        var main = new MainWindow();
        Check(main.Background is System.Windows.Media.SolidColorBrush brush &&
              brush.Color.ToString() == "#FF101419", "Dark window");
        if (Environment.GetEnvironmentVariable("MT07_HIL_PREVIEW") is { } preview &&
            main.Content is FrameworkElement content)
        {
            main.Content = null;
            var surface = new System.Windows.Controls.Border
            {
                Background = main.Background, Child = content, DataContext = main.DataContext
            };
            const int width = 1260, height = 900;
            surface.Measure(new Size(width, height));
            surface.Arrange(new Rect(0, 0, width, height));
            surface.UpdateLayout();
            var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap(width, height, 96, 96,
                System.Windows.Media.PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));
            using var stream = System.IO.File.Create(preview);
            encoder.Save(stream);
        }
    }
}
