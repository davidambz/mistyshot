# End-to-end helpers for MistyShot: simulated keys/mouse and screen grabs.
# Usage: . .\tools\e2e.ps1   then call the functions.

Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Threading;

public static class E2E {
    [DllImport("user32.dll")] static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint f, UIntPtr e);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindow(string c, string t);
    [DllImport("user32.dll")] static extern IntPtr PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, System.Text.StringBuilder s, int n);

    public static void Init() { SetProcessDpiAwarenessContext(new IntPtr(-4)); }

    public static void Click(int x, int y) {
        SetCursorPos(x, y); Thread.Sleep(80);
        mouse_event(2, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(60);
        mouse_event(4, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(80);
    }
    public static void RightClick(int x, int y) {
        SetCursorPos(x, y); Thread.Sleep(80);
        mouse_event(8, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(60);
        mouse_event(16, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(80);
    }
    public static void Move(int x, int y) { SetCursorPos(x, y); Thread.Sleep(80); }
    public static void Drag(int x0, int y0, int x1, int y1) {
        SetCursorPos(x0, y0); Thread.Sleep(100);
        mouse_event(2, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(80);
        for (int i = 1; i <= 10; i++) {
            SetCursorPos(x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10); Thread.Sleep(30);
        }
        Thread.Sleep(80);
        mouse_event(4, 0, 0, 0, UIntPtr.Zero); Thread.Sleep(100);
    }
    // vk with optional ctrl / shift.
    public static void Key(byte vk, bool ctrl, bool shift = false) {
        if (ctrl) { keybd_event(0x11, 0, 0, UIntPtr.Zero); Thread.Sleep(30); }
        if (shift) { keybd_event(0x10, 0, 0, UIntPtr.Zero); Thread.Sleep(30); }
        keybd_event(vk, 0, 0, UIntPtr.Zero); Thread.Sleep(40);
        keybd_event(vk, 0, 2, UIntPtr.Zero); Thread.Sleep(30);
        if (shift) { keybd_event(0x10, 0, 2, UIntPtr.Zero); Thread.Sleep(30); }
        if (ctrl) { keybd_event(0x11, 0, 2, UIntPtr.Zero); }
        Thread.Sleep(50);
    }
    public static void Command(int id) {
        IntPtr h = FindWindow("MistyShotTray", null);
        PostMessage(h, 0x0111, new IntPtr(id), IntPtr.Zero);
        Thread.Sleep(150);
    }
    public static void TrayMenu() {  // WM_TRAY with WM_CONTEXTMENU (version 4 layout)
        IntPtr h = FindWindow("MistyShotTray", null);
        PostMessage(h, 0x8001, IntPtr.Zero, new IntPtr(0x007B));
    }
    public static string Foreground() {
        var sb = new System.Text.StringBuilder(256);
        GetWindowText(GetForegroundWindow(), sb, 256);
        return sb.ToString();
    }
    public static void Grab(int x, int y, int w, int h, string path) {
        using (var bmp = new Bitmap(w, h))
        using (var g = Graphics.FromImage(bmp)) {
            g.CopyFromScreen(x, y, 0, 0, new Size(w, h));
            bmp.Save(path, ImageFormat.Png);
        }
    }
}
"@
[E2E]::Init()

$VK_SNAPSHOT = 0x2C; $VK_P = 0x50; $VK_O = 0x4F; $VK_ESCAPE = 0x1B; $VK_RETURN = 0x0D

function Newest($dir) {
    Get-ChildItem $dir -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
}
