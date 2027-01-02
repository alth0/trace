using System.IO;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace Mt07;

internal sealed record RecordingViewModel(string FileName, DateTime Date, long Size, string Summary)
{
    internal static RecordingViewModel Read(FileInfo file)
    {
        try { return new(file.FullName, file.LastWriteTime, file.Length, ReplayLog.Read(file.FullName).Summary); }
        catch (Exception e) { return new(file.FullName, file.LastWriteTime, file.Length, e.Message); }
    }
}

public partial class MainWindow
{
    private readonly Dictionary<string, RecordingViewModel> cache = new(StringComparer.OrdinalIgnoreCase);
    private int libraryGeneration;

    private void Navigate_Click(object sender, RoutedEventArgs e) => Navigate(int.Parse((string)((Button)sender).Tag));
    private void Navigate(int page)
    {
        Button[] buttons = [Nav0, Nav1, Nav2, Nav3];
        StackPanel[] panels = [LivePage, RecordingsPage, DevicePage, DiagnosticsPage];
        for (int i = 0; i < buttons.Length; i++)
        {
            buttons[i].Background = RideGauges.Brush(page == i ? "#17675E" : "#182329");
            panels[i].Visibility = page == i ? Visibility.Visible : Visibility.Collapsed;
        }
        Body.ScrollToTop();
        libraryGeneration++;
        if (page == 1) RefreshLibrary();
    }

    private void LayoutLive(object sender, SizeChangedEventArgs e)
    {
        bool narrow = e.NewSize.Width < 790;
        Grid.SetColumnSpan(CockpitCard, narrow ? 2 : 1);
        Grid.SetColumn(RoutePanel, narrow ? 0 : 1);
        Grid.SetColumnSpan(RoutePanel, narrow ? 2 : 1);
        Grid.SetRow(RoutePanel, narrow ? 1 : 0);
        RoutePanel.Margin = new Thickness(narrow ? 0 : 14, 0, 0, 0);
    }

    private void Advanced_Click(object sender, RoutedEventArgs e) =>
        AdvancedPanel.Visibility = AdvancedPanel.IsVisible ? Visibility.Collapsed : Visibility.Visible;

    private void Refresh_Click(object sender, RoutedEventArgs e) => RefreshLibrary();
    private async void RefreshLibrary()
    {
        int generation = ++libraryGeneration;
        RideList.Children.Clear();
        LibraryStatus.Text = "Reading MotoLog files…";
        try
        {
            string? active = capture?.Path;
            var files = await Task.Run(() => Directory.CreateDirectory(Capture.DirectoryPath).GetFiles("*.mlog")
                .Where(f => !string.Equals(f.FullName, active, StringComparison.OrdinalIgnoreCase))
                .OrderByDescending(f => f.LastWriteTime).ToList());
            if (generation != libraryGeneration || closing) return;
            LibraryStatus.Text = files.Count == 0 ? "Your saved rides will appear here." : $"{files.Count} saved recordings";
            foreach (var file in files)
            {
                if (!cache.TryGetValue(file.FullName, out var item) || file.LastWriteTime != item.Date || file.Length != item.Size)
                    item = await Task.Run(() => RecordingViewModel.Read(file));
                if (generation != libraryGeneration || closing) return;
                cache[file.FullName] = item;
                AddRide(item);
            }
        }
        catch (Exception error) { if (generation == libraryGeneration) LibraryStatus.Text = error.Message; }
    }

    private void AddRide(RecordingViewModel ride)
    {
        var card = new StackPanel();
        card.Children.Add(new TextBlock { Text = Path.GetFileName(ride.FileName), Style = (Style)FindResource("SectionTitle") });
        card.Children.Add(new TextBlock { Text = $"{ride.Date:g}     ·     {ride.Size / 1048576.0:F1} MB\n{ride.Summary}",
            LineHeight = 23, Foreground = (System.Windows.Media.Brush)FindResource("Muted") });
        var row = new WrapPanel { Margin = new Thickness(0, 12, 0, 0) };
        void Action(string title, RoutedEventHandler handler)
        {
            var button = new Button { Content = title };
            button.Click += handler;
            row.Children.Add(button);
        }
        string path = ride.FileName;
        Action("Review", async (_, _) => await Review(path));
        Action("Export", (_, _) => Export(path));
        Action("Rename", (_, _) => RenameRide(path));
        Action("Delete", (_, _) =>
        {
            if (MessageBox.Show(this, $"Delete {Path.GetFileName(path)} permanently?", "Delete recording",
                MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) != MessageBoxResult.Yes) return;
            Change(() => File.Delete(path));
        });
        card.Children.Add(row);
        RideList.Children.Add(new Border { Style = (Style)FindResource("CardStyle"), Child = card });
    }

    private void Change(Action change)
    {
        try { change(); RefreshLibrary(); }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Recordings"); }
    }

    private void RenameRide(string path)
    {
        var name = new TextBox { Text = Path.GetFileNameWithoutExtension(path), Padding = new Thickness(8) };
        var ok = new Button { Content = "Rename", IsDefault = true, Margin = new Thickness(0, 12, 0, 0) };
        var dialog = new Window { Owner = this, Title = "Rename recording", Style = (Style)FindResource("DarkWindow"),
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Width = 400, SizeToContent = SizeToContent.Height,
            Content = new StackPanel { Margin = new Thickness(20), Children = { name, ok } } };
        ok.Click += (_, _) => dialog.DialogResult = true;
        if (dialog.ShowDialog() != true) return;
        string stem = name.Text.Trim();
        if (stem.Length == 0 || stem.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
        { MessageBox.Show(this, "Enter a valid file name."); return; }
        Change(() => File.Move(path, Path.Combine(Capture.DirectoryPath, stem + ".mlog")));
    }

    private async Task Review(string path)
    {
        try
        {
            var log = await Task.Run(() => ReplayLog.Read(path));
            if (!closing) new ReplayWindow(log, Path.GetFileName(path)) { Owner = this }.Show();
        }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Replay"); }
    }

    private async void Import_Click(object sender, RoutedEventArgs e)
    {
        var open = new OpenFileDialog { Filter = "MotoLog recording|*.mlog" };
        if (open.ShowDialog(this) != true) return;
        string sourceFile = open.FileName;
        try
        {
            await Task.Run(() =>
            {
                ReplayLog.Read(sourceFile);
                Directory.CreateDirectory(Capture.DirectoryPath);
                File.Copy(sourceFile, Path.Combine(Capture.DirectoryPath, Path.GetFileName(sourceFile)));
            });
            RefreshLibrary();
        }
        catch (Exception error) { MessageBox.Show(this, error.Message, "Import"); }
    }
}
