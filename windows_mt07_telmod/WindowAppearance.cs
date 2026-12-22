using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;

namespace Mt07;

internal static class WindowAppearance
{
    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    public static void Apply(Window window)
    {
        int enabled = 1;
        var handle = new WindowInteropHelper(window).Handle;
        // The current Windows dark title bar attribute is 20; older builds used 19.
        if (DwmSetWindowAttribute(handle, 20, ref enabled, sizeof(int)) != 0)
            DwmSetWindowAttribute(handle, 19, ref enabled, sizeof(int));
    }
}
