# register-ime-admin.ps1 (must run elevated): install .ime + register KLID E0200804
Copy-Item 'G:\nysrf\build\Release\nysrf.ime' "$env:SystemRoot\System32\nysrf.ime" -Force
$k = 'HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\E0200804'
reg add "$k" /v 'Ime File' /t REG_SZ /d 'nysrf.ime' /f | Out-Null
reg add "$k" /v 'Layout File' /t REG_SZ /d 'KBDUS.DLL' /f | Out-Null
reg add "$k" /v 'Layout Text' /t REG_SZ /d 'nysrf pinyin' /f | Out-Null
reg delete 'HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\E0010804' /f | Out-Null
Write-Host ('ime installed: ' + (Test-Path "$env:SystemRoot\System32\nysrf.ime"))
