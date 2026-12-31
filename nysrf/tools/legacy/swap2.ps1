# swap2.ps1 (elevated): point weasel CLSID at nysrf.dll
Copy-Item 'G:\nysrf\build\Release\nysrf.dll' 'C:\Windows\System32\nysrf.dll' -Force
$clsid = '{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}'
reg add "HKLM\SOFTWARE\Classes\CLSID\$clsid\InprocServer32" /ve /t REG_SZ /d 'C:\Windows\System32\nysrf.dll' /f | Out-Null
Write-Host 'swapped'
