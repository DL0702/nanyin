$ErrorActionPreference = 'Continue'

Write-Output "=== 18:00 之后的 Application Error / AppHang ==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddMinutes(-30); Id = 1000, 1001, 1002 } -MaxEvents 20 -ErrorAction Stop |
        ForEach-Object {
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 300) { $m = $m.Substring(0, 300) }
            Write-Output ("[" + $_.TimeCreated.ToString('HH:mm:ss') + "] id=" + $_.Id)
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== WER 报告里最近出现的应用名 ==="
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddMinutes(-30); Id = 1001 } -MaxEvents 15 -ErrorAction Stop |
        ForEach-Object {
            $app = ''
            if ($_.Message -match 'P1:\s*([^\r\n|]+)') { $app = $Matches[1].Trim() }
            $evt = ''
            if ($_.Message -match '事件名称:\s*(\S+)') { $evt = $Matches[1] }
            Write-Output ("  [" + $_.TimeCreated.ToString('HH:mm:ss') + "] " + $evt + "  " + $app)
        }
} catch { }

Write-Output ""
Write-Output "=== 最近 30 分钟内谁在跑 ==="
Get-Process -ErrorAction SilentlyContinue |
    Where-Object { $_.MainWindowHandle -ne 0 } |
    Select-Object -First 15 |
    ForEach-Object { Write-Output ("  " + $_.Name + " pid=" + $_.Id + " start=" + $_.StartTime.ToString('HH:mm:ss')) }
