$ErrorActionPreference = 'Stop'
$out = 'G:\nysrf-fix-backup\localdumps-rwork.log'
"start" | Out-File $out -Encoding UTF8

# 支持 Rwork 可能的各种进程名
$names = @('Rwork3.0.exe', 'Rwork.exe', 'RWork.exe', 'Rwork3.exe')

$base = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps'
if (-not (Test-Path $base)) { New-Item -Path $base -Force | Out-Null }

$dumpDir = 'C:\ProgramData\nysrf\crashes'
New-Item -ItemType Directory -Path $dumpDir -Force | Out-Null
# 确保所有用户都能写这个目录（崩溃时是 Rwork 的账号写）
try {
    & icacls $dumpDir /grant '*S-1-1-0:(OI)(CI)M' 2>&1 | Out-Null
    ('icacls ok') | Out-File $out -Append -Encoding UTF8
} catch {
    ('icacls failed: ' + $_.Exception.Message) | Out-File $out -Append -Encoding UTF8
}

foreach ($n in $names) {
    $k = Join-Path $base $n
    New-Item -Path $k -Force | Out-Null
    New-ItemProperty -Path $k -Name DumpFolder -PropertyType ExpandString -Value $dumpDir -Force | Out-Null
    New-ItemProperty -Path $k -Name DumpType   -PropertyType DWord        -Value 2       -Force | Out-Null
    New-ItemProperty -Path $k -Name DumpCount  -PropertyType DWord        -Value 10      -Force | Out-Null
    ('configured: ' + $n) | Out-File $out -Append -Encoding UTF8
}

# 顺带把引擎也再确认一遍
$k = Join-Path $base 'nysrf_server.exe'
New-ItemProperty -Path $k -Name DumpFolder -PropertyType ExpandString -Value $dumpDir -Force | Out-Null
New-ItemProperty -Path $k -Name DumpType   -PropertyType DWord        -Value 2       -Force | Out-Null
('configured: nysrf_server.exe') | Out-File $out -Append -Encoding UTF8

# 列出当前配置
Get-ChildItem $base | ForEach-Object { ('  key: ' + $_.PSChildName) | Out-File $out -Append -Encoding UTF8 }
'done' | Out-File $out -Append -Encoding UTF8
