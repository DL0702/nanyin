$ErrorActionPreference = 'Continue'

Write-Output "=== 1. 引擎 / 管道 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($e) {
    $e.Refresh()
    Write-Output ("  engine RUNNING pid=" + $e.Id + " threads=" + $e.Threads.Count + " cpu=" + [math]::Round($e.CPU, 1) + "s")
} else {
    Write-Output "  engine NOT RUNNING"
}
Write-Output ("  pipe: " + (Test-Path '\\.\pipe\nysrf-ipc'))

Write-Output ""
Write-Output "=== 2. 润工作进程 ==="
$names = @('Rwork3.0', 'Rwork', 'rwork', 'RWork')
foreach ($n in $names) {
    foreach ($p in (Get-Process -Name $n -ErrorAction SilentlyContinue)) {
        $p.Refresh()
        $hung = 'n/a'
        if ($p.MainWindowHandle -ne 0) {
            $hung = (Get-Process -Id $p.Id -ErrorAction SilentlyContinue).Responding
        }
        Write-Output ("  " + $p.Name + " pid=" + $p.Id + " start=" + $p.StartTime.ToString('MM-dd HH:mm') + " threads=" + $p.Threads.Count + " responding=" + $hung)
    }
}

Write-Output ""
Write-Output "=== 3. 润工作的窗口类名（决定走哪条代码路径）==="
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WC {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    public static string Cls(IntPtr h) {
        var sb = new StringBuilder(256);
        GetClassNameW(h, sb, 256);
        return sb.ToString();
    }
}
'@ -ErrorAction SilentlyContinue
$fg = [WC]::GetForegroundWindow()
$fpid = 0
[void][WC]::GetWindowThreadProcessId($fg, [ref]$fpid)
$fp = Get-Process -Id $fpid -ErrorAction SilentlyContinue
Write-Output ("  foreground: hwnd=" + $fg + " cls=" + [WC]::Cls($fg) + " pid=" + $fpid + " proc=" + $(if ($fp) { $fp.Name } else { '?' }))

Write-Output ""
Write-Output "=== 4. 谁加载了 nysrf DLL ==="
foreach ($p in (Get-Process -ErrorAction SilentlyContinue)) {
    if ($p.Id -eq $PID) { continue }
    try {
        $m = $p.Modules | Where-Object { $_.ModuleName -like 'nysrf*' }
        if ($m) { Write-Output ("  " + $p.Name + " pid=" + $p.Id + " -> " + (Split-Path $m[0].FileName -Leaf)) }
    } catch { }
}

Write-Output ""
Write-Output "=== 5. heartbeat 尾部 ==="
$hb = 'C:\ProgramData\nysrf\heartbeat.txt'
if (Test-Path $hb) {
    Get-Content $hb -Encoding Unicode -ErrorAction SilentlyContinue | Select-Object -Last 8 | ForEach-Object { Write-Output ("  " + $_) }
    Write-Output ("  last write: " + (Get-Item $hb).LastWriteTime)
} else {
    Write-Output "  no heartbeat"
}

Write-Output ""
Write-Output "=== 6. 注册表两个视图 ==="
$c = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
Write-Output ("  64: " + (Get-ItemProperty ("HKLM:\Software\Classes\CLSID\$c\InprocServer32") -Name '(default)' -ErrorAction SilentlyContinue).'(default)')
Write-Output ("  32: " + (Get-ItemProperty ("HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$c\InprocServer32") -Name '(default)' -ErrorAction SilentlyContinue).'(default)')
