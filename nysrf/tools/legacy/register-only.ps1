# register-only.ps1: regsvr32 unregister+register while ctfmon is running (no ctfmon restart).
# UAC prompt expected.
$dll = 'G:\nysrf\build\Release\nysrf.dll'
$inner = '/c regsvr32 /s /u "' + $dll + '" & regsvr32 /s "' + $dll + '"'
$p = Start-Process cmd.exe -ArgumentList '/c', $inner -Verb RunAs -Wait -PassThru
Write-Host "regsvr32 exit: $($p.ExitCode)"
