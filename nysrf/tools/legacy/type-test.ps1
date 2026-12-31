# type-test.ps1 v4: raise notepad via title-bar click, focus text area, type via real keys
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class TT4 {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  public struct RECT { public int L, T, R, B; }
}
"@
Add-Type -AssemblyName System.Windows.Forms
$p = Get-Process notepad -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $p) { Write-Host 'FAIL: no notepad'; exit 1 }
$h = $p.MainWindowHandle
[TT4]::ShowWindow($h, 9) | Out-Null
[TT4]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 300
$r = New-Object TT4+RECT
[TT4]::GetWindowRect($h, [ref]$r) | Out-Null
# 1) click title bar to raise the window
$tx = [int](($r.L + $r.R) / 2)
$ty = [int]($r.T + 18)
[TT4]::SetCursorPos($tx, $ty) | Out-Null
Start-Sleep -Milliseconds 120
[TT4]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
[TT4]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 200
# 2) click text area center
$cx = [int](($r.L + $r.R) / 2)
$cy = [int]($r.T + 300)
[TT4]::SetCursorPos($cx, $cy) | Out-Null
Start-Sleep -Milliseconds 120
[TT4]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
[TT4]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 250
[System.Windows.Forms.SendKeys]::SendWait('^{END}')
Start-Sleep -Milliseconds 150
[System.Windows.Forms.SendKeys]::SendWait('{ENTER}nihao ')
Write-Host ("typed hwnd=$h")
