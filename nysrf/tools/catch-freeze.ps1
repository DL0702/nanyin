# High-frequency IME freeze recorder.
# Samples every 250ms; writes a rolling record and marks spikes.
# ASCII-only on purpose.
#
# Usage: powershell -ExecutionPolicy Bypass -File G:\nysrf\tools\catch-freeze.ps1
#   Ctrl+C to stop. Results in C:\ProgramData\nysrf\freeze.txt
#
# It records, every 250 ms:
#   - nysrf_server CPU delta (the engine)
#   - nysrf_server thread count / handle count / memory
#   - every Rwork*/wps*/et*/WeChat/DingTalk process CPU delta
#   - total system CPU
# A "SPIKE" block is dumped (60 samples) whenever:
#   * engine CPU delta > 25% of one core, OR
#   * total system CPU > 60%

$ErrorActionPreference = 'SilentlyContinue'
$out = 'C:\ProgramData\nysrf\freeze.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'
"===== recorder started $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') =====" | Out-File $out -Encoding UTF8

$watchNames = @('nysrf_server','Rwork3.0','wps','et','WeChat','Weixin','DingTalk','QQ','chrome','msedge','Code','devenv')
$prev = @{}      # id -> cpu seconds
$prevT = [Environment]::TickCount
$spikeLeft = 0
$spikeCount = 0
$n = 0

Write-Host "recording... type in Rwork/WPS now. Ctrl+C to stop." -ForegroundColor Cyan
Write-Host "result: $out" -ForegroundColor Cyan

while ($true) {
    Start-Sleep -Milliseconds 250
    $now = [Environment]::TickCount
    $dt = ($now - $prevT) / 1000.0
    if ($dt -le 0) { continue }
    $prevT = $now
    $n++

    $line = @()
    $engPct = 0.0

    foreach ($p in (Get-Process -ErrorAction SilentlyContinue | Where-Object { $watchNames -contains $_.Name })) {
        $p.Refresh()
        $c = $p.CPU
        $id = $p.Id
        if ($prev.ContainsKey($id)) {
            $pct = (($c - $prev[$id]) / $dt) * 100
            if ($p.Name -eq 'nysrf_server') { $engPct = $pct }
            if ($pct -gt 5) {
                $line += ("{0}({1})={2:N0}%" -f $p.Name, $id, $pct)
            }
        }
        $prev[$id] = $c
    }

    $sysCpu = 0
    try { $sysCpu = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 0 -MaxSamples 1 -ErrorAction SilentlyContinue).CounterSamples[0].CookedValue } catch {}

    $eng = Get-Process nysrf_server -ErrorAction SilentlyContinue
    $engInfo = ''
    if ($eng) {
        $eng.Refresh()
        $engInfo = ("thr={0} hnd={1} mem={2}MB" -f $eng.Threads.Count, $eng.HandleCount, [math]::Round($eng.WorkingSet64/1MB,0))
    } else {
        $engInfo = 'ENGINE-GONE'
    }

    $spike = ($engPct -gt 25) -or ($sysCpu -gt 60)
    if ($spike) {
        if ($spikeLeft -eq 0) {
            $spikeCount++
            $hdr = "### SPIKE #{0} at {1}  engine={2:N0}%  sys={3:N0}%  {4}" -f $spikeCount, (Get-Date -Format 'HH:mm:ss.fff'), $engPct, $sysCpu, $engInfo
            Write-Host $hdr -ForegroundColor Red
            Add-Content -Path $out -Value $hdr -Encoding UTF8
            $spikeLeft = 240      # 60 seconds of detail at 250ms
        }
    }

    if ($spikeLeft -gt 0) {
        $spikeLeft--
        $detail = "[{0}] eng={1:N0}% sys={2:N0}% {3}  {4}" -f (Get-Date -Format 'HH:mm:ss.fff'), $engPct, $sysCpu, $engInfo, ($line -join ' ')
        Add-Content -Path $out -Value $detail -Encoding UTF8
        Write-Host $detail -ForegroundColor Yellow
    } elseif ($n % 120 -eq 0) {
        # heartbeat every 30 s when quiet
        $hb = "[{0}] heartbeat eng={1:N0}% sys={2:N0}% {3}" -f (Get-Date -Format 'HH:mm:ss'), $engPct, $sysCpu, $engInfo
        Add-Content -Path $out -Value $hb -Encoding UTF8
    }
}
