$ErrorActionPreference = 'Continue'

Write-Output "=== 今天所有 Application Error（不限 nysrf）==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-8); Id = 1000 } -MaxEvents 30 -ErrorAction Stop |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 400) { $m = $m.Substring(0, 400) }
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "]")
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  none or error: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 今天所有 AppHang（程序卡死）==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-8); Id = 1002 } -MaxEvents 20 -ErrorAction Stop |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 300) { $m = $m.Substring(0, 300) }
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] " + $m)
        }
} catch {
    Write-Output ("  none")
}

Write-Output ""
Write-Output "=== 今天 WER 报告里出现的应用名 ==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddHours(-8); Id = 1001 } -MaxEvents 40 -ErrorAction Stop |
        ForEach-Object {
            $app = ''
            if ($_.Message -match 'P1:\s*([^\r\n|]+)') { $app = $Matches[1].Trim() }
            $evt = ''
            if ($_.Message -match '事件名称:\s*(\S+)') { $evt = $Matches[1] }
            Write-Output ("  [" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] " + $evt + "  " + $app)
        }
} catch {
    Write-Output ("  none")
}

Write-Output ""
Write-Output "=== Rwork3.0 进程现在在不在 ==="
$r = Get-Process -Name 'Rwork3.0' -ErrorAction SilentlyContinue
if ($r) {
    foreach ($p in $r) {
        Write-Output ("  pid=" + $p.Id + " start=" + $p.StartTime.ToString('MM-dd HH:mm:ss') + " threads=" + $p.Threads.Count + " mainWin=" + $p.MainWindowHandle)
    }
} else {
    Write-Output "  Rwork3.0 没在运行（可能已经退出了）"
}
