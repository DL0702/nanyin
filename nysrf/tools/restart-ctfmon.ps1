# Force-restart ctfmon with elevation and VERIFY the pid changed.
$old = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
Write-Host "old ctfmon pid: $old"
Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile', '-Command', 'Stop-Process -Name ctfmon -Force; Start-Sleep 1' | Out-Null
Start-Sleep -Seconds 2
$new = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
if (-not $new) {
  Start-Process "$env:SystemRoot\System32\ctfmon.exe"
  Start-Sleep -Seconds 2
  $new = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
}
Write-Host "new ctfmon pid: $new"
if ($old -ne $new) { Write-Host 'CTFMON_RESTARTED' } else { Write-Host 'CTFMON_NOT_RESTARTED' }
