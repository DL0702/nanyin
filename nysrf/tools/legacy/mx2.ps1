# mx2.ps1: activate nysrf, focus+type into notepad, screenshot
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class F2 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
}
"@
& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Milliseconds 500
$p = Get-Process notepad -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $p) {
  Start-Process "$env:SystemRoot\System32\notepad.exe"
  Start-Sleep -Seconds 2
  $p = Get-Process notepad | Select-Object -First 1
}
[F2]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
[F2]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 400
Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.SendKeys]::SendWait('^{END}{ENTER}nihao ')
Start-Sleep -Milliseconds 800
Add-Type -AssemblyName System.Drawing
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
$bmp.Save("$env:TEMP\mx_nysrf_notepad.png")
$g.Dispose(); $bmp.Dispose()
Write-Host 'mx_nysrf_notepad done'
