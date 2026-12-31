# convert-trace.ps1 (elevated): convert pml to csv
$pm = 'G:\nysrf\tools\sysinternals\Procmon64.exe'
$pml = 'C:\Users\dl\AppData\Local\Temp\nysrf_trace3.pml'
$csv = 'C:\Users\dl\AppData\Local\Temp\nysrf_trace3.csv'
if (Test-Path $csv) { Remove-Item $csv -Force }
Start-Process $pm -ArgumentList @('/AcceptEula', "/OpenLog $pml", "/SaveAs $csv") -Wait
Write-Host ('csv exists: ' + (Test-Path $csv))
