# install-ime.ps1 - install the IMM32 IME properly so it shows up in Win+Space.
#
# Why this is needed: register-ime64.ps1 only writes the HKLM keyboard-layout key and the
# HKCU profile entry. That makes the layout resolvable, but it is NOT in the user's installed
# input-method list, so Win+Space does not offer it and apps refuse WM_INPUTLANGCHANGEREQUEST
# to it (verified: Notepad stayed on 0x08040804 and our ImeInquire was never called).
#
# ImmInstallIME() is the documented API for installing an IME: it copies/registers the layout
# under HKLM and adds the keyboard to the calling user's input-method list. It needs
# administrator rights, so this script elevates itself (one UAC prompt).
#
# Keep this file ASCII-only (PowerShell 5.1 decodes BOM-less .ps1 as ANSI).
$ErrorActionPreference = 'Stop'

$imeFile = 'C:\Windows\System32\nysrf.ime'
$text = 'nysrf Pinyin'

if (-not (Test-Path $imeFile)) {
  Write-Error "not found: $imeFile  (run tools\register-ime64.ps1 first)"
  exit 1
}

$inner = @'
Add-Type -Namespace NysrfInstall -Name Api -MemberDefinition @"
[DllImport("imm32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr ImmInstallIME(string imeFile, string layoutText);
[DllImport("imm32.dll", CharSet=CharSet.Unicode)] public static extern int ImmGetDescription(IntPtr hkl, System.Text.StringBuilder buf, int n);
"@
$h = [NysrfInstall.Api]::ImmInstallIME('C:\Windows\System32\nysrf.ime', 'nysrf Pinyin')
Write-Host ("ImmInstallIME -> 0x{0:X8}" -f $h.ToInt64())
if ($h -eq [IntPtr]::Zero) { Write-Host 'FAILED (returned NULL)'; exit 1 }
$sb = New-Object System.Text.StringBuilder 256
[void][NysrfInstall.Api]::ImmGetDescription($h, $sb, 256)
Write-Host ("description: {0}" -f $sb.ToString())
'@

$tmp = Join-Path $env:TEMP 'nysrf-install-ime-inner.ps1'
Set-Content -Path $tmp -Value $inner -Encoding ASCII

Write-Host "elevating (UAC) ..."
$p = Start-Process powershell.exe -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',$tmp -Verb RunAs -Wait -PassThru
Write-Host "elevated exit: $($p.ExitCode)"

Write-Host ""
Write-Host "HKCU input-method list (zh-Hans-CN):"
$k = 'HKCU:\Control Panel\International\User Profile\zh-Hans-CN'
if (Test-Path $k) {
  (Get-ItemProperty $k).PSObject.Properties |
    Where-Object { $_.Name -notmatch '^PS' } |
    ForEach-Object { Write-Host ("  {0} = {1}" -f $_.Name, $_.Value) }
}
Write-Host ""
Write-Host "Now press Win+Space (or reopen the language list) and look for 'nysrf Pinyin'."
