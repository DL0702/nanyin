# restore-weasel.ps1 (elevated): restore weasel.dll path for its CLSID
$clsid = '{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}'
reg add "HKLM\SOFTWARE\Classes\CLSID\$clsid\InprocServer32" /ve /t REG_SZ /d 'C:\Windows\system32\weasel.dll' /f | Out-Null
Write-Host 'weasel CLSID restored'
