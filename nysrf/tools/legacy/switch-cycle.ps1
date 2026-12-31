# switch-cycle.ps1: hold Win, tap Space $Taps times, screenshot each state, release.
param([int]$Taps = 1)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void SetCursorPos(int x, int y);
}
"@
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

function Shot([string]$name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $bmp.Save("$env:TEMP\$name.png")
  $g.Dispose(); $bmp.Dispose()
}

[K]::SetCursorPos(1200, 700) | Out-Null
Start-Sleep -Milliseconds 150
[K]::keybd_event(0x5B, 0, 0, [UIntPtr]::Zero)   # LWIN down
Start-Sleep -Milliseconds 250
for ($i = 1; $i -le $Taps; $i++) {
  [K]::keybd_event(0x20, 0, 0, [UIntPtr]::Zero) # SPACE down
  Start-Sleep -Milliseconds 90
  [K]::keybd_event(0x20, 0, 2, [UIntPtr]::Zero) # SPACE up (KEYEVENTF_KEYUP)
  Start-Sleep -Milliseconds 450
  Shot "switch_tap$i"
}
[K]::keybd_event(0x5B, 0, 2, [UIntPtr]::Zero)   # LWIN up
Start-Sleep -Milliseconds 400
Shot "switch_final"
Write-Host "done taps=$Taps"
