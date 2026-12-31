$ErrorActionPreference = 'Continue'

Write-Output "=== 12-15 今天的 Application Error / AppHang ==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-24); Id = 1000, 1001, 1002 } -MaxEvents 40 -ErrorAction Stop |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 260) { $m = $m.Substring(0, 260) }
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] id=" + $_.Id)
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 看门狗最后 30 行 ==="
if (Test-Path 'C:\ProgramData\nysrf\watchdog.log') {
    Get-Content 'C:\ProgramData\nysrf\watchdog.log' -Encoding Unicode -ErrorAction SilentlyContinue | Select-Object -Last 30 | ForEach-Object { Write-Output ("  " + $_) }
}

Write-Output ""
Write-Output "=== 引擎当前状态 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($e) { $e.Refresh(); Write-Output ("  pid=" + $e.Id + " start=" + $e.StartTime.ToString('MM-dd HH:mm:ss') + " threads=" + $e.Threads.Count + " cpu=" + [math]::Round($e.CPU, 1)) }
else { Write-Output "  NOT RUNNING" }
Write-Output ("  pipe: " + (Test-Path '\\.\pipe\nysrf-ipc'))

Write-Output ""
Write-Output "=== crashes 目录 ==="
Get-ChildItem 'C:\ProgramData\nysrf\crashes' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | ForEach-Object {
    Write-Output ("  " + $_.Name + "  " + [math]::Round($_.Length / 1MB, 1) + "MB  " + $_.LastWriteTime.ToString('MM-dd HH:mm:ss'))
}

Write-Output ""
Write-Output "=== 谁加载了 nysrf DLL（现在） ==="
foreach ($p in (Get-Process -ErrorAction SilentlyContinue)) {
    if ($p.Id -eq $PID) { continue }
    try {
        $m = $p.Modules | Where-Object { $_.ModuleName -like 'nysrf*' }
        if ($m) { Write-Output ("  " + $p.Name + " pid=" + $p.Id + " -> " + (Split-Path $m[0].FileName -Leaf)) }
    } catch { }
}
