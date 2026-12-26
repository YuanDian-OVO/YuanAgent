param(
    [int]$ProcessId,
    [string]$OutFile,
    [string]$Mode = "printwindow"
)
# Captures the top-level window of a process to PNG at physical pixel resolution.
Add-Type -AssemblyName System.Drawing
$src = @'
using System;
using System.Runtime.InteropServices;
using System.Drawing;
using System.Drawing.Imaging;
public class YuanCapture {
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdcBlt, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int idx);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    public static string Capture(IntPtr hwnd, string path, string mode, bool focus) {
        SetProcessDPIAware();
        if (focus) { ShowWindow(hwnd, 9); SetForegroundWindow(hwnd); BringWindowToTop(hwnd); System.Threading.Thread.Sleep(400); }
        RECT r; GetWindowRect(hwnd, out r);
        int w = r.Right - r.Left, h = r.Bottom - r.Top;
        if (w <= 0 || h <= 0) return "bad-rect " + w + "x" + h;
        using (var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(bmp)) {
                if (mode == "screen") {
                    g.CopyFromScreen(r.Left, r.Top, 0, 0, new Size(w, h), CopyPixelOperation.SourceCopy);
                } else {
                    IntPtr hdc = g.GetHdc();
                    PrintWindow(hwnd, hdc, 2);
                    g.ReleaseHdc(hdc);
                }
            }
            bmp.Save(path, ImageFormat.Png);
        }
        return w + "x" + h + " foreground=" + (GetForegroundWindow() == hwnd);
    }
    public static string Rects(IntPtr hwnd) {
        SetProcessDPIAware();
        RECT r; GetWindowRect(hwnd, out r);
        return r.Left + "," + r.Top + " " + (r.Right - r.Left) + "x" + (r.Bottom - r.Top);
    }
}
'@
Add-Type -TypeDefinition $src -ReferencedAssemblies System.Drawing
$p = Get-Process -Id $ProcessId -ErrorAction Stop
$hwnd = $p.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { throw "Process $ProcessId has no main window" }
$focus = ($Mode -eq "screen")
Write-Output ([YuanCapture]::Capture($hwnd, $OutFile, $Mode, $focus))
