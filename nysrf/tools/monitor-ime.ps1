# 输入法卡死/崩溃监控 —— 在卡死发生时自动抓证据
#
# 用法（普通 PowerShell 窗口，管理员权限更好）：
#   powershell -ExecutionPolicy Bypass -File G:\nysrf\tools\monitor-ime.ps1
#
# 它会每 2 秒采样一次：
#   · nysrf_server.exe 的 CPU 增量（>50% 说明在空转）
#   · 线程数、内存
#   · 是否有 WPS / 润工作 等宿主进程
# 一旦连续 3 次采样 CPU 增量超过阈值，就把当时的现场写到：
#   C:\ProgramData\nysrf\monitor.txt
# 并持续记录 30 秒的详细数据。
#
# 发现问题后把 monitor.txt 发我。

$ErrorActionPreference = 'SilentlyContinue'
$out = 'C:\ProgramData\nysrf\monitor.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'

function W($msg) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $msg
    Write-Host $line
    Add-Content -Path $out -Value $line -Encoding UTF8
}

"===== 监控开始 $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') =====" | Out-File $out -Encoding UTF8
W "采样间隔 2 秒，CPU 增量阈值 1.0 秒（=50% 单核）"

$spins = 0
$alerted = $false
$lastAlert = [datetime]::MinValue

while ($true) {
    $p = Get-Process nysrf_server -ErrorAction SilentlyContinue
    if (-not $p) {
        W "引擎不在运行（可能崩了或被重启）"
        Start-Sleep -Seconds 2
        continue
    }

    $c1 = $p.CPU
    Start-Sleep -Seconds 2
    $p2 = Get-Process nysrf_server -ErrorAction SilentlyContinue
    if (-not $p2) { W "引擎在这 2 秒内消失了（崩溃？）"; continue }
    $p2.Refresh()
    $delta = [math]::Round($p2.CPU - $c1, 3)

    # 宿主进程（有这些说明用户正在打字）
    $hosts = @()
    foreach ($n in @('et', 'wps', 'Rwork', 'Rwork3', 'WeChat', 'DingTalk', 'chrome', 'msedge')) {
        $hp = Get-Process $n -ErrorAction SilentlyContinue
        if ($hp) { $hosts += "$n($($hp.Count))" }
    }

    $line = ("CPU+{0}s  线程={1}  内存={2}MB  宿主={3}" -f
             $delta, $p2.Threads.Count, [math]::Round($p2.WorkingSet64/1MB,1), ($hosts -join ','))
    W $line

    if ($delta -ge 1.0) {
        $spins++
    } else {
        $spins = 0
        $alerted = $false
    }

    if ($spins -ge 3 -and -not $alerted) {
        $alerted = $true
        W "★★★ 检测到引擎空转！开始 30 秒详细采样 ★★★"
        for ($i = 0; $i -lt 15; $i++) {
            $q = Get-Process nysrf_server -ErrorAction SilentlyContinue
            if (-not $q) { W "  引擎消失了"; break }
            $q.Refresh()
            $before = $q.CPU
            Start-Sleep -Seconds 2
            $q.Refresh()
            W ("  明细 #{0}: CPU+{1}s 线程={2} 句柄={3} 内存={4}MB" -f
               $i, [math]::Round($q.CPU - $before, 3), $q.Threads.Count, $q.HandleCount, [math]::Round($q.WorkingSet64/1MB,1))
        }
        W "★★★ 详细采样结束 ★★★"
    }
}
