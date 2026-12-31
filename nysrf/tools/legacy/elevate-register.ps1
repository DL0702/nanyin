# Register/re-register nysrf IME and enable for current user. Triggers one UAC prompt.
$dll = 'G:\nysrf\build\Release\nysrf.dll'
$exe = 'G:\nysrf\build\Release\nysrf_server.exe'
if (-not (Test-Path $dll)) { Write-Error "not found: $dll"; exit 1 }

$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$profGuid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}'

# 1) regsvr32 (elevated)
try {
  $inner = '/c regsvr32 /s /u "' + $dll + '" & regsvr32 /s "' + $dll + '"'
  $p = Start-Process cmd.exe -ArgumentList '/c', $inner -Verb RunAs -Wait -PassThru
  Write-Host "regsvr32 exit: $($p.ExitCode)"
} catch {
  Write-Host "UAC canceled or failed: $_"
  exit 1
}

# 2) Enable for current user (HKCU, no admin needed)
$up = 'HKCU\Control Panel\International\User Profile\zh-Hans-CN'
$valName = '0804:' + $clsid + $profGuid
reg add "$up" /v "$valName" /t REG_DWORD /d 4 /f | Out-Null
$lp = 'HKLM\SOFTWARE\Microsoft\CTF\TIP\' + $clsid + '\LanguageProfile\0x0804\' + $profGuid
reg add "$lp" /v Enable /t REG_DWORD /d 1 /f | Out-Null
$so = 'HKCU\Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000804\{34745C63-B2F0-4784-8B67-5E12C8701A31}\00000002'
reg add "$so" /v CLSID /t REG_SZ /d "$clsid" /f | Out-Null
reg add "$so" /v Profile /t REG_SZ /d "$profGuid" /f | Out-Null
reg add "$so" /v KeyboardLayout /t REG_DWORD /d 0 /f | Out-Null

# 3) Restart ctfmon to refresh CTF cache
$p = Start-Process cmd.exe -ArgumentList '/c', 'taskkill /f /im ctfmon.exe' -Verb RunAs -Wait -PassThru
Start-Sleep -Seconds 2
if (-not (Get-Process ctfmon -ErrorAction SilentlyContinue)) {
  Start-Process "$env:SystemRoot\System32\ctfmon.exe"
}
$running = Get-Process nysrf_server -ErrorAction SilentlyContinue
if (-not $running) { Start-Process $exe }
Write-Host 'registered + enabled + ctfmon refreshed'
