# install-dll.ps1: self-elevating wrapper
Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', 'G:\nysrf\tools\install-dll-admin.ps1' | Out-Null
Write-Host 'dll install attempted'
