using System.IO;

namespace Mt07;

internal static class BleDiagnostics
{
    private static readonly object Gate = new();
    public static string LogPath => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MT07", "ble-connection.log");
    public static void Log(string message, bool reset = false)
    {
        lock (Gate)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(LogPath)!);
                string entry = $"{DateTime.Now:HH:mm:ss.fff} {message}{Environment.NewLine}";
                if (reset) File.WriteAllText(LogPath, entry);
                else File.AppendAllText(LogPath, entry);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }
    public static string Read()
    {
        lock (Gate) return File.Exists(LogPath) ? File.ReadAllText(LogPath) : "No BLE connection attempt recorded.";
    }
}
