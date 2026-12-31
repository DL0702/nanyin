# reload-ime.ps1 - after rebuilding the TIP DLL, show which processes still run the OLD code,
# and optionally restart them so they pick up the new DLL.
#
# Why this is needed: the TSF DLL is loaded into every app that uses the IME (explorer.exe,
# editors, chat apps ...). Windows maps the image into memory, so overwriting the file on
# disk does NOT change the code already running in those processes. Rebuilding alone is
# therefore not enough - the host process has to be restarted. This bit us once: a key-handling
# fix was committed and rebuilt, but explorer.exe kept running the pre-fix DLL, so
# Delete/Backspace still failed in the Explorer rename box.
#
# Usage:
#   powershell -File tools\reload-ime.ps1                    # just list
#   powershell -File tools\reload-ime.ps1 -Restart explorer  # restart explorer
#   powershell -File tools\reload-ime.ps1 -Restart explorer,Snipaste
param(
  [string[]]$Restart = @()
)

$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$dll = Join-Path $root 'build\Release\nysrf.dll'

if (-not (Test-Path $dll)) {
  Write-Output "DLL not found: $dll  (run build.bat first)"
  exit 1
}
$dllTime = (Get-Item $dll).LastWriteTime
Write-Output "DLL: $dll"
Write-Output ("     built {0}" -f $dllTime)
Write-Output ""

$holders = @()
Get-Process -ErrorAction SilentlyContinue | ForEach-Object {
  $p = $_
  if ($p.Id -eq $PID) { return }
  try {
    $hit = $p.Modules | Where-Object { $_.ModuleName -like 'nysrf*' }
    if ($hit) { $holders += [pscustomobject]@{ Name = $p.ProcessName; Id = $p.Id; Start = $p.StartTime } }
  } catch {}
}

if (-not $holders.Count) {
  Write-Output "No process currently has the IME DLL loaded."
  exit 0
}

$stale = @()
Write-Output "Processes using the IME DLL:"
foreach ($h in $holders | Sort-Object Start) {
  $state = if ($h.Start -gt $dllTime) { 'NEW' } else { 'OLD  <- needs restart' }
  Write-Output ("  {0,-22} pid={1,-7} started={2}  {3}" -f $h.Name, $h.Id, $h.Start, $state)
  if ($h.Start -le $dllTime) { $stale += $h }
}

Write-Output ""
if (-not $stale.Count) {
  Write-Output "All of them already run the current DLL."
  exit 0
}

Write-Output ("{0} process(es) still run the OLD code:" -f $stale.Count)
foreach ($s in $stale) { Write-Output ("  " + $s.Name) }

if (-not $Restart.Count) {
  Write-Output ""
  Write-Output "Re-run with -Restart <name>[,<name>...] to restart them, e.g."
  Write-Output "  powershell -File tools\reload-ime.ps1 -Restart explorer"
  exit 0
}

foreach ($name in $Restart) {
  $targets = Get-Process -Name $name -ErrorAction SilentlyContinue
  if (-not $targets) { Write-Output "  $name : not running, skipped"; continue }
  $path = $null
  try { $path = $targets[0].Path } catch {}
  Write-Output ("  restarting {0} ({1} instance(s)) ..." -f $name, $targets.Count)
  $targets | Stop-Process -Force -ErrorAction SilentlyContinue
  Start-Sleep -Seconds 2
  if ($path) {
    Start-Process $path -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
  } else {
    Write-Output ("  could not read path for {0}; start it manually" -f $name)
  }
  $now = Get-Process -Name $name -ErrorAction SilentlyContinue
  if ($now) { Write-Output ("  {0} back, started {1}" -f $name, $now[0].StartTime) }
  else { Write-Output ("  {0} did NOT come back - start it manually" -f $name) }
}

Write-Output ""
Write-Output "Done. Note: explorer.exe usually restarts itself (the desktop shell)."
