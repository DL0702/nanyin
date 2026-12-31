# inputswitch.ps1: post WM_INPUTLANGCHANGEREQUEST to a window. Usage: -Hwnd 854170
param([int]$Hwnd = 0)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class IMS2 {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
if ($Hwnd -eq 0) { Write-Host 'no hwnd'; exit 1 }
[IMS2]::PostMessage([IntPtr]$Hwnd, 0x0050, [IntPtr]::Zero, [IntPtr]0xE0200804) | Out-Null
Start-Sleep -Milliseconds 400
Write-Host "input switch requested to E0200804 on hwnd $Hwnd"
