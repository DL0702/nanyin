# mx1.ps1 v2: activate weasel, focus+type into notepad, screenshot (fixed quoting)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class F1 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
}
"@
& G:\nysrf\build\Release\activate_ime.exe '{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}' '{3D02CAB6-2B8E-4781-BA20-1C9267529467}' | Out-Null
Start-Sleep -Milliseconds 500
$p = Get-Process notepad -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $p) {
  Start-Process "$env:SystemRoot\System32\notepad.exe"
  Start-Sleep -Seconds 2
  $p = Get-Process notepad | Select-Object -First 1
}
[F1]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
[F1]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 400
Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.SendKeys]::SendWait('^{END}{ENTER}nihao ')
Start-Sleep -Milliseconds 800
Add-Type -AssemblyName System.Drawing
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
$bmp.Save("$env:TEMP\mx_weasel_notepad.png")
$g.Dispose(); $bmp.Dispose()
Write-Host 'mx_weasel_notepad done'
