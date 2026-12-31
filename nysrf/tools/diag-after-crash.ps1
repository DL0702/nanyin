$ErrorActionPreference = 'Continue'

Write-Output "=== 1. 崩溃转储 ==="
$cd = 'C:\ProgramData\nysrf\crashes'
if (Test-Path $cd) {
    $d = Get-ChildItem $cd -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending
    if ($d) {
        Write-Output ("  找到 " + $d.Count + " 个文件:")
        $d | Select-Object -First 10 | ForEach-Object {
            Write-Output ("    " + $_.Name + "  " + [math]::Round($_.Length / 1MB, 1) + "MB  " + $_.LastWriteTime.ToString('MM-dd HH:mm:ss'))
        }
    } else {
        Write-Output "  目录为空（没有崩溃转储）"
    }
} else {
    Write-Output "  目录不存在"
}

Write-Output ""
Write-Output "=== 2. 引擎 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($e) {
    $e.Refresh()
    Write-Output ("  RUNNING pid=" + $e.Id + " start=" + $e.StartTime.ToString('MM-dd HH:mm:ss') + " threads=" + $e.Threads.Count)
} else {
    Write-Output "  NOT RUNNING"
}
Write-Output ("  pipe: " + (Test-Path '\\.\pipe\nysrf-ipc'))

Write-Output ""
Write-Output "=== 3. Rwork 进程 ==="
$r = Get-Process -Name 'Rwork3.0' -ErrorAction SilentlyContinue
if ($r) {
    foreach ($p in $r) { Write-Output ("  pid=" + $p.Id + " start=" + $p.StartTime.ToString('MM-dd HH:mm:ss') + " threads=" + $p.Threads.Count) }
} else {
    Write-Output "  Rwork3.0 没在运行"
}

Write-Output ""
Write-Output "=== 4. 今天 12:00 之后的所有 Application Error / AppHang ==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-8); Id = 1000, 1001, 1002 } -MaxEvents 40 -ErrorAction Stop |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 300) { $m = $m.Substring(0, 300) }
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] id=" + $_.Id + " " + $_.ProviderName)
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 5. 看门狗最近的异常记录 ==="
if (Test-Path 'C:\ProgramData\nysrf\watchdog.log') {
    Get-Content 'C:\ProgramData\nysrf\watchdog.log' -Encoding Unicode -ErrorAction SilentlyContinue |
        Select-String 'server not running|failed|error' | Select-Object -Last 8 | ForEach-Object { Write-Output ("  " + $_.Line) }
}

Write-Output ""
Write-Output "=== 6. LocalDumps 配置还在不在 ==="
$base = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps'
foreach ($n in @('Rwork3.0.exe', 'RWork.exe', 'nysrf_server.exe')) {
    $k = Join-Path $base $n
    if (Test-Path $k) {
        $p = Get-ItemProperty $k -ErrorAction SilentlyContinue
        Write-Output ("  " + $n + "  DumpType=" + $p.DumpType + "  Folder=" + $p.DumpFolder)
    } else {
        Write-Output ("  " + $n + "  NOT CONFIGURED")
    }
}
