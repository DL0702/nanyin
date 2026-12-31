$ErrorActionPreference = 'Continue'

Write-Output "=== 1. 最近的应用程序错误（Application Error / AppCrash）==="
$since = (Get-Date).AddDays(-3)
try {
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = $since; Id = 1000, 1001, 1026 } -MaxEvents 40 -ErrorAction Stop |
        ForEach-Object {
            $msg = $_.Message -replace "`r?`n", ' | '
            if ($msg.Length -gt 400) { $msg = $msg.Substring(0, 400) }
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] id=" + $_.Id + " " + $_.ProviderName)
            Write-Output ("    " + $msg)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 2. 只筛 Rwork / nysrf 相关的崩溃 ==="
try {
    Get-WinEvent -LogName 'Application' -MaxEvents 300 -ErrorAction Stop |
        Where-Object { $_.Message -match 'Rwork|nysrf' } |
        Select-Object -First 15 |
        ForEach-Object {
            Write-Output ("[" + $_.TimeCreated.ToString('MM-dd HH:mm:ss') + "] id=" + $_.Id + " " + $_.ProviderName)
            $m = $_.Message -replace "`r?`n", ' | '
            if ($m.Length -gt 300) { $m = $m.Substring(0, 300) }
            Write-Output ("    " + $m)
        }
} catch {
    Write-Output ("  读取失败: " + $_.Exception.Message)
}

Write-Output ""
Write-Output "=== 3. Windows 错误报告（WER）目录里的最近记录 ==="
foreach ($d in @("$env:LOCALAPPDATA\CrashDumps", "$env:LOCALAPPDATA\Microsoft\Windows\WER\ReportArchive", "$env:LOCALAPPDATA\Microsoft\Windows\WER\ReportQueue", 'C:\ProgramData\Microsoft\Windows\WER\ReportArchive')) {
    if (Test-Path $d) {
        Write-Output ("  " + $d)
        Get-ChildItem $d -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 5 | ForEach-Object {
            Write-Output ("    " + $_.Name + "  " + $_.LastWriteTime.ToString('MM-dd HH:mm'))
        }
    }
}

Write-Output ""
Write-Output "=== 4. CrashDumps 里有没有 Rwork 的 .dmp ==="
Get-ChildItem "$env:LOCALAPPDATA\CrashDumps" -Filter '*.dmp' -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 8 |
    ForEach-Object { Write-Output ("  " + $_.Name + "  " + [math]::Round($_.Length / 1MB, 1) + "MB  " + $_.LastWriteTime.ToString('MM-dd HH:mm')) }
