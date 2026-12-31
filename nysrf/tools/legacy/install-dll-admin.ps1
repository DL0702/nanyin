# install-dll-admin.ps1 (must run elevated)
Copy-Item 'G:\nysrf\build\Release\nysrf.dll' "$env:SystemRoot\System32\nysrf.dll" -Force
$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
reg add "HKLM\SOFTWARE\Classes\CLSID\$clsid" /ve /t REG_SZ /d 'nysrf Text Service' /f | Out-Null
reg add "HKLM\SOFTWARE\Classes\CLSID\$clsid\InprocServer32" /ve /t REG_SZ /d 'C:\Windows\System32\nysrf.dll' /f | Out-Null
reg add "HKLM\SOFTWARE\Classes\CLSID\$clsid\InprocServer32" /v ThreadingModel /t REG_SZ /d Apartment /f | Out-Null
Write-Host ('installed: ' + (Test-Path "$env:SystemRoot\System32\nysrf.dll"))
