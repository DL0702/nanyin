# shift-test-edge.ps1: 在 Edge(Chromium) 里实测 Shift 独击切换，靠日志判定
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class F2 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
}
"@

& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Milliseconds 600

Start-Process 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe' -ArgumentList 'about:blank' | Out-Null
Start-Sleep -Seconds 4
$p = Get-Process msedge -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $p) { Write-Output "FAIL: no edge window"; exit 1 }
Write-Output ("edge pid={0}" -f $p.Id)
[F2]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
[F2]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 700

# Shift 独击两次，中间隔 1.2s
[F2]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 90
[F2]::keybd_event(0x10, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 1200
[F2]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 90
[F2]::keybd_event(0x10, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 600

Write-Output '=== log tail ==='
$src = Join-Path $env:TEMP 'nysrf-ime.log'
Get-Content -Encoding Unicode $src -Tail 12 | Where-Object { $_ -match 'shift' }
