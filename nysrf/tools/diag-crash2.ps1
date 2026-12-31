$ErrorActionPreference = 'Continue'

Write-Output "=== 1. 引擎状态 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($e) {
    $e.Refresh()
    Write-Output ("  RUNNING pid=" + $e.Id + " start=" + $e.StartTime.ToString('MM-dd HH:mm:ss') + " threads=" + $e.Threads.Count + " mem=" + [math]::Round($e.WorkingSet64 / 1MB) + "MB")
} else {
    Write-Output "  NOT RUNNING"
}
Write-Output ("  pipe: " + (Test-Path '\\.\pipe\nysrf-ipc'))

Write-Output ""
Write-Output "=== 2. 崩溃转储 ==="
$cd = 'C:\ProgramData\nysrf\crashes'
if (Test-Path $cd) {
    $dumps = Get-ChildItem $cd -Filter '*.dmp' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending
    if ($dumps) {
        Write-Output ("  找到 " + $dumps.Count + " 个转储:")
        $dumps | Select-Object -First 5 | ForEach-Object {
            Write-Output ("    " + $_.Name + "  " + [math]::Round($_.Length / 1MB, 1) + "MB  " + $_.LastWriteTime.ToString('MM-dd HH:mm:ss'))
        }
    } else {
        Write-Output "  目录里没有 .dmp"
    }
    Write-Output ("  目录内容:")
    Get-ChildItem $cd -ErrorAction SilentlyContinue | Select-Object -First 10 | ForEach-Object { Write-Output ("    " + $_.Name) }
} else {
    Write-Output ("  目录不存在: " + $cd)
}

Write-Output ""
Write-Output "=== 3. LocalDumps 注册表是否生效 ==="
$k = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\nysrf_server.exe'
if (Test-Path $k) {
    Write-Output ("  DumpFolder = " + (Get-ItemProperty $k -Name DumpFolder -ErrorAction SilentlyContinue).DumpFolder)
    Write-Output ("  DumpType   = " + (Get-ItemProperty $k -Name DumpType -ErrorAction SilentlyContinue).DumpType)
} else {
    Write-Output "  注册表项不存在!"
}

Write-Output ""
Write-Output "=== 4. 看门狗最近的重启记录 ==="
if (Test-Path 'C:\ProgramData\nysrf\watchdog.log') {
    Get-Content 'C:\ProgramData\nysrf\watchdog.log' -Encoding Unicode -ErrorAction SilentlyContinue |
        Select-String 'server not running|failed|error' | Select-Object -Last 12 | ForEach-Object { Write-Output ("  " + $_.Line) }
}

Write-Output ""
Write-Output "=== 5. 最近的引擎崩溃事件（今天）==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-12); Id = 1000, 1001 } -MaxEvents 30 -ErrorAction Stop |
        Where-Object { $_.Message -match 'nysrf' } |
        Select-Object -First 10 |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 350) { $m = $m.Substring(0, 350) }
            Write-Output ("  [" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] id=" + $_.Id)
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}
