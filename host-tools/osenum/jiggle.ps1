Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class MouseJiggle {
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int X, int Y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint dwFlags, uint dx, uint dy, uint dwData, UIntPtr dwExtraInfo);
    public static void Move(int x, int y) { SetCursorPos(x, y); mouse_event(0x0001, 0, 0, 0, UIntPtr.Zero); }
}
"@
for ($i = 0; $i -lt 30; $i++) {
    $x = 100 + ($i % 10) * 40
    $y = 100 + [int]($i / 10) * 50
    [MouseJiggle]::Move($x, $y)
    Start-Sleep -Milliseconds 80
}
