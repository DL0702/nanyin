# trace-load.ps1: capture procmon trace while switching input to nysrf and typing
$pm = 'G:\nysrf\tools\sysinternals\Procmon64.exe'
$log = "$env:TEMP\nysrf_trace.pml"
if (Test-Path $log) { Remove-Item $log -Force }
Start-Process $pm -ArgumentList @('/AcceptEula', '/Quiet', '/Minimized', "/BackingFile $log")
Start-Sleep -Seconds 2
& G:\nysrf\build\Release\activate_ime.exe '{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}' '{FA550B04-5AD7-411F-A5AC-CA038EC515D7}' | Out-Null
Start-Sleep -Seconds 2
& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Seconds 2
Stop-Process -Name Procmon64 -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2
Write-Host "trace saved: $log"
