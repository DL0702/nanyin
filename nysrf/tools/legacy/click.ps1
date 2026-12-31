# click.ps1: move cursor and left click. Usage: powershell -File click.ps1 -X 100 -Y 200
param([int]$X = 0, [int]$Y = 0)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Mouse {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
}
"@
[Mouse]::SetCursorPos($X, $Y) | Out-Null
Start-Sleep -Milliseconds 120
[Mouse]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)  # LEFTDOWN
[Mouse]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)  # LEFTUP
Write-Host "clicked $X $Y"
