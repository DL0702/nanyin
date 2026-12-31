# trace3.ps1: capture while starting notepad under default=nysrf and typing
$pm = 'G:\nysrf\tools\sysinternals\Procmon64.exe'
$dir = 'C:\Users\dl\AppData\Local\Temp'
$pml = "$dir\nysrf_trace3.pml"
if (Test-Path $pml) { Remove-Item $pml -Force }
Start-Process $pm -ArgumentList @('/AcceptEula', '/Quiet', '/Minimized', "/BackingFile $pml")
Start-Sleep -Seconds 2
Start-Process "$env:SystemRoot\System32\notepad.exe"
Start-Sleep -Seconds 3
& G:\nysrf\build\Release\activate_ime.exe | Out-Null
Start-Sleep -Seconds 2
Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.SendKeys]::SendWait('nihao ')
Start-Sleep -Seconds 3
Start-Process $pm -ArgumentList '/AcceptEula', '/Terminate' -Wait
Start-Sleep -Seconds 2
Write-Host "trace3 done: $pml"
