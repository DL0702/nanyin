# register-ime64.ps1 - deploy the IMM32 channel (nysrf.ime) and register it as an input method.
#
# Deploy: the 64-bit DLL goes to System32 and the 32-bit one to SysWOW64, both under the SAME
# name nysrf.ime (that is how IMM32 resolves it per process architecture). The build produces
# architecture-tagged names, this script renames on deploy:
#     build\Release\nysrf64.ime   ->  C:\Windows\System32\nysrf.ime
#     build32\Release\nysrf32.ime ->  C:\Windows\SysWOW64\nysrf.ime
#
# Register: three places, all needed for the layout to actually be accepted:
#   1) HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\<KLID>   (elevated)
#   2) HKCU\Keyboard Layout\Preload                                    (loaded at logon)
#   3) HKCU\Control Panel\International\User Profile\zh-Hans-CN        (shown by Win+Space)
#
# Why -Klid: the previous id E0200804 was rejected by Windows before our ImeInquire ever ran
# (LoadKeyboardLayout returned 0, the layout never appeared in the input list, and
# %TEMP%\nysrf-ime64.log got no entry after a reboot) even though the DLL itself loads fine
# (LoadLibraryW succeeds, all 10 required exports resolve). Real Chinese IMM32 IMEs use
# E00x0804 slots (E0010804 = quanpin, E0040804 = zhinenABC, E00E0804 = old MSPY), so the
# trailing "E020" is the prime suspect. This script can retry with another id.
#
# NOTE: keep this file ASCII-only (PowerShell 5.1 decodes BOM-less .ps1 as ANSI).
param(
  [string]$Klid = 'E0010804',
  [string]$LayoutText = 'nysrf Pinyin',
  [switch]$SkipDeploy
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$src64 = Join-Path $root 'build\Release\nysrf64.ime'
$src32 = Join-Path $root 'build32\Release\nysrf32.ime'

if (-not $SkipDeploy) {
  if (-not (Test-Path $src64)) { Write-Error "not found: $src64  (run build.bat first)"; exit 1 }
} elseif (-not (Test-Path 'C:\Windows\System32\nysrf.ime')) {
  Write-Error "System32\nysrf.ime missing and -SkipDeploy given"; exit 1
}

# ---------- elevated part ----------
$lines = @()
if (-not $SkipDeploy) {
  $lines += 'copy /y "{0}" "C:\Windows\System32\nysrf.ime"' -f $src64
  if (Test-Path $src32) { $lines += 'copy /y "{0}" "C:\Windows\SysWOW64\nysrf.ime"' -f $src32 }
}
$lines += 'reg add "HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\{0}" /v "IME file" /t REG_SZ /d "nysrf.ime" /f' -f $Klid
$lines += 'reg add "HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\{0}" /v "Layout File" /t REG_SZ /d "KBDUS.DLL" /f' -f $Klid
$lines += 'reg add "HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\{0}" /v "Layout Text" /t REG_SZ /d "{1}" /f' -f $Klid, $LayoutText
# drop the previously rejected id so it cannot confuse the language list
foreach ($old in @('E0200804')) {
  if ($old -ne $Klid) {
    $lines += 'reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\{0}" /f 2>nul' -f $old
  }
}
$inner = $lines -join ' & '

Write-Host "elevating (UAC) ... KLID = $Klid"
$p = Start-Process cmd.exe -ArgumentList '/c', $inner -Verb RunAs -Wait -PassThru
Write-Host "elevated exit: $($p.ExitCode)"

# ---------- per-user part (no elevation) ----------
# Preload: index 3 keeps the existing 1=0804 2=0409 layout untouched
$pre = 'HKCU:\Keyboard Layout\Preload'
if (-not (Test-Path $pre)) { New-Item -Path $pre -Force | Out-Null }
New-ItemProperty -Path $pre -Name '3' -Value $Klid -PropertyType String -Force | Out-Null
Write-Host "Preload 3 = $Klid"

# language list entry: <langid>:<KLID> = <order>
$k = 'HKCU:\Control Panel\International\User Profile\zh-Hans-CN'
if (-not (Test-Path $k)) { New-Item -Path $k -Force | Out-Null }
foreach ($old in @('E0200804')) {
  if ($old -ne $Klid) {
    Remove-ItemProperty -Path $k -Name ('0804:' + $old) -ErrorAction SilentlyContinue
  }
}
New-ItemProperty -Path $k -Name ('0804:' + $Klid) -Value 5 -PropertyType String -Force | Out-Null
Write-Host "User profile entry: 0804:$Klid = 5"

Write-Host ""
Write-Host "--- input-method list now ---"
(Get-ItemProperty $k).PSObject.Properties | Where-Object { $_.Name -notmatch '^PS' } |
  ForEach-Object { Write-Host ("  {0} = {1}" -f $_.Name, $_.Value) }
