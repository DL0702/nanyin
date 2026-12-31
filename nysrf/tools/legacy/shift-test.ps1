# shift-test.ps1: 在新开的记事本里实测 Shift 独击切中/英，靠 nysrf-ime.log 判定
# 用法: powershell -NoProfile -ExecutionPolicy Bypass -File tools\shift-test.ps1
$ErrorActionPreference = 'Stop'
$Utf8 = [System.Text.Encoding]::UTF8
Add-Type -AssemblyName System.Windows.Forms

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class F1 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
}
"@

# 1) 激活 nysrf（默认 GUID 即 nysrf）
& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Milliseconds 600

# 2) 新开一个记事本（不动用户已打开的窗口）
Start-Process "$env:SystemRoot\System32\notepad.exe" | Out-Null
Start-Sleep -Seconds 2
$p = Get-Process notepad -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } |
  Sort-Object StartTime -Descending | Select-Object -First 1
if (-not $p) { Write-Output "FAIL: no notepad"; exit 1 }
[F1]::ShowWindow($p.MainWindowHandle, 9) | Out-Null
[F1]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 500

# 3) 光标去文档尾 + 新行
[System.Windows.Forms.SendKeys]::SendWait('^{END}{ENTER}')
Start-Sleep -Milliseconds 300

# 4) Shift 独击 #1（期望：切到英文）
[F1]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 90
[F1]::keybd_event(0x10, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 400

# 5) 敲 n —— 英文模式下应开英文联想（eng=1）
[System.Windows.Forms.SendKeys]::SendWait('n')
Start-Sleep -Milliseconds 400
[System.Windows.Forms.SendKeys]::SendWait('{ESC}')   # 收掉英文组合，回干净态
Start-Sleep -Milliseconds 300

# 6) Shift 独击 #2（期望：切回中文）
[F1]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 90
[F1]::keybd_event(0x10, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 400

# 7) 敲 nihao+空格 —— 中文模式应上屏"你好"
[System.Windows.Forms.SendKeys]::SendWait('nihao ')
Start-Sleep -Milliseconds 800

# 8) 输出日志尾部
Write-Output '=== log tail ==='
$src = Join-Path $env:TEMP 'nysrf-ime.log'
Get-Content -Encoding Unicode $src -Tail 30 | Where-Object { $_ -match 'shift|\[key\]|\[heal\]' }
