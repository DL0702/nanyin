# swap-experiment.ps1 (elevated): temporarily point weasel's CLSID at nysrf.dll
# 目的：鉴别 TIP 装载/按键路由是否与 DLL 本体相关
$clsid = '{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}'
$key = "HKLM\SOFTWARE\Classes\CLSID\$clsid\InprocServer32"
reg add "$key" /ve /t REG_SZ /d 'C:\Windows\System32\nysrf.dll' /f | Out-Null
Write-Host 'weasel CLSID now points to nysrf.dll (TEMPORARY)'
Write-Host 'restore with: reg add ... /d C:\Windows\system32\weasel.dll'
