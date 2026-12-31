$ErrorActionPreference = 'Continue'

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class HUNG {
    [DllImport("user32.dll")]
    public static extern bool IsHungAppWindow(IntPtr h);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll")]
    public static extern bool CloseHandle(IntPtr h);
    // 用 WaitForSingleObject 探活：进程句柄 + 0 超时，返回 signaled 说明进程已退出
    [DllImport("kernel32.dll")]
    public static extern uint WaitForSingleObject(IntPtr h, uint ms);
    public static bool Alive(uint pid) {
        IntPtr h = OpenProcess(0x1000, false, pid);
        if (h == IntPtr.Zero) return false;
        uint r = WaitForSingleObject(h, 0);
        CloseHandle(h);
        return r == 0x102;  // WAIT_TIMEOUT = 还在跑
    }
}
'@ -ErrorAction SilentlyContinue

Write-Output "=== 引擎状态 + 呼吸检测 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if (-not $e) {
    Write-Output "  引擎没在运行"
    exit
}
$e.Refresh()
Write-Output ("  pid=" + $e.Id + " threads=" + $e.Threads.Count + " mem=" + [math]::Round($e.WorkingSet64 / 1MB) + "MB")
$c1 = $e.CPU
Start-Sleep -Seconds 2
$e.Refresh()
Write-Output ("  CPU: " + [math]::Round($c1, 2) + "s -> " + [math]::Round($e.CPU, 2) + "s  (2秒增量 " + [math]::Round($e.CPU - $c1, 2) + "s)")
Write-Output ("  responds to WaitForSingleObject probe: " + [HUNG]::Alive([uint32]$e.Id))

Write-Output ""
Write-Output "=== 管道能不能连上（最关键：hang 的话连不上或超时）==="
$sw = [System.Diagnostics.Stopwatch]::StartNew()
try {
    $pipe = New-Object System.IO.Pipes.NamedPipeClientStream('.', 'nysrf-ipc', [System.IO.Pipes.PipeDirection]::InOut)
    $pipe.Connect(2000)
    $sw.Stop()
    Write-Output ("  连接成功，耗时 " + $sw.ElapsedMilliseconds + " ms")
    $pipe.Dispose()
} catch {
    $sw.Stop()
    Write-Output ("  连接失败/超时，耗时 " + $sw.ElapsedMilliseconds + " ms: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 引擎线程栈快照（哪个线程在忙）==="
$e.Refresh()
$busy = 0
$idle = 0
foreach ($t in $e.Threads) {
    switch ($t.ThreadState) {
        'Running' { $busy++ }
        'Wait' { $idle++ }
        'Standby' { $idle++ }
        default { }
    }
}
Write-Output ("  Running=" + $busy + "  Wait/Standby=" + $idle + "  总=" + $e.Threads.Count)
$e.Threads | Group-Object ThreadState | ForEach-Object { Write-Output ("    " + $_.Name + ": " + $_.Count) }
$e.Threads | Group-Object WaitReason | Where-Object { $_.Name } | ForEach-Object { Write-Output ("    wait=" + $_.Name + ": " + $_.Count) }
