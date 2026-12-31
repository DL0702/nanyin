# move.ps1: move cursor only. Usage: powershell -File move.ps1 -X 100 -Y 200
param([int]$X = 0, [int]$Y = 0)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M2 {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
}
"@
[M2]::SetCursorPos($X, $Y) | Out-Null
Write-Host "moved $X $Y"
