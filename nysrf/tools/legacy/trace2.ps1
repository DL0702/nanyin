# trace2.ps1: procmon capture during profile switch, then auto-convert to CSV
$dir = 'C:\Users\dl\AppData\Local\Temp'
$pm = 'G:\nysrf\tools\sysinternals\Procmon64.exe'
$pml = "$dir\nysrf_trace2.pml"
$csv = "$dir\nysrf_trace2.csv"
if (Test-Path $pml) { Remove-Item $pml -Force }
# 先激活微软拼音（起点状态）
& G:\nysrf\build\Release\activate_ime.exe '{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}' '{FA550B04-5AD7-411F-A5AC-CA038EC515D7}' | Out-Null
Start-Sleep -Seconds 1
Start-Process $pm -ArgumentList @('/AcceptEula', '/Quiet', '/Minimized', "/BackingFile $pml")
Start-Sleep -Seconds 3
# 切换到 nysrf（触发装载）
& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Seconds 4
# 停止捕获
Start-Process $pm -ArgumentList '/AcceptEula', '/Terminate' -Wait
Start-Sleep -Seconds 2
# 转 CSV（提权避免文件占用问题）
Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile', '-Command', "Start-Process '$pm' -ArgumentList '/AcceptEula','/OpenLog','$pml','/SaveAs','$csv'"
Start-Sleep -Seconds 15
if (Test-Path $csv) { Write-Host "CSV OK: $((Get-Item $csv).Length) bytes" } else { Write-Host 'CSV FAILED' }
