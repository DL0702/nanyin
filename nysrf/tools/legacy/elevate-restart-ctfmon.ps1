# UAC: 补写 profile Enable 并重启 ctfmon，强制 CTF 重新扫描 TIP 注册
$key = "HKLM\SOFTWARE\Microsoft\CTF\TIP\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}\LanguageProfile\0x0804\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}"
$inner = 'reg add "' + $key + '" /v Enable /t REG_DWORD /d 1 /f & taskkill /f /im ctfmon.exe'
try {
  $p = Start-Process cmd.exe -ArgumentList "/c", $inner -Verb RunAs -Wait -PassThru
  Write-Host "elevated exit: $($p.ExitCode)"
} catch {
  Write-Host "UAC canceled or failed: $_"
  exit 1
}
Start-Sleep -Seconds 2
$alive = Get-Process ctfmon -ErrorAction SilentlyContinue
if (-not $alive) {
  Start-Process "$env:SystemRoot\System32\ctfmon.exe"
  Write-Host "ctfmon started"
} else {
  Write-Host "ctfmon respawned automatically"
}
