# diagnose-ime.ps1 - figure out why Windows refuses to load the nysrf IMM32 keyboard layout.
#
# Two parts:
#   A) policy scan (no elevation): group-policy / WDAC / AppLocker / IME restrictions that
#      could make the OS reject an unsigned third-party IME.
#   B) elevated: call ImmInstallIMEW and report its return value AND GetLastError, then
#      immediately try LoadKeyboardLayout to see whether the same process can activate it.
#
# Keep this file ASCII-only (PowerShell 5.1 decodes BOM-less .ps1 as ANSI).
$ErrorActionPreference = 'Continue'
$Klid = 'E0010804'
$imeFile = 'C:\Windows\System32\nysrf.ime'

Write-Host "================ A) policy scan ================"
$paths = @(
  'HKLM:\SOFTWARE\Policies\Microsoft\Windows\Control Panel\International',
  'HKLM:\SOFTWARE\Policies\Microsoft\Windows\AppCompat',
  'HKLM:\SOFTWARE\Policies\Microsoft\Windows\SrpV2',
  'HKLM:\SOFTWARE\Policies\Microsoft\Windows\Safer\CodeIdentifiers',
  'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System',
  'HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy',
  'HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard',
  'HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity',
  'HKCU:\Software\Microsoft\CTF',
  'HKCU:\Software\Microsoft\Windows\CurrentVersion\Policies'
)
foreach ($p in $paths) {
  if (Test-Path $p) {
    Write-Host "  [$p]"
    (Get-ItemProperty $p -ErrorAction SilentlyContinue).PSObject.Properties |
      Where-Object { $_.Name -notmatch '^PS' } |
      ForEach-Object { Write-Host ("      {0} = {1}" -f $_.Name, $_.Value) }
  }
}

Write-Host ""
Write-Host "  WDAC / CI policy files:"
$ci = 'C:\Windows\System32\CodeIntegrity'
if (Test-Path $ci) {
  Get-ChildItem $ci -File -ErrorAction SilentlyContinue |
    Select-Object -First 12 Name, Length, LastWriteTime |
    ForEach-Object { Write-Host ("      {0}  {1}B  {2}" -f $_.Name, $_.Length, $_.LastWriteTime) }
}

Write-Host ""
Write-Host "  Installed input methods seen by CTF (TSF) - informational:"
$ctf = 'HKLM:\SOFTWARE\Microsoft\CTF\TIP'
if (Test-Path $ctf) {
  Get-ChildItem $ctf -ErrorAction SilentlyContinue | Select-Object -First 8 |
    ForEach-Object { Write-Host ("      {0}" -f $_.PSChildName) }
}

Write-Host ""
Write-Host "  Policy for 'Turn off IME default input mode' / language-bar restrictions:"
foreach ($k in @('HKLM:\SOFTWARE\Policies\Microsoft\Windows\Control Panel\Desktop',
                 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\Explorer')) {
  if (Test-Path $k) {
    (Get-ItemProperty $k -ErrorAction SilentlyContinue).PSObject.Properties |
      Where-Object { $_.Name -notmatch '^PS' } |
      ForEach-Object { Write-Host ("      [{0}] {1} = {2}" -f $k, $_.Name, $_.Value) }
  }
}

Write-Host ""
Write-Host "================ B) ImmInstallIME (elevated) ================"
$inner = @'
$ErrorActionPreference = 'Continue'
Add-Type -Namespace Diag -Name Api -MemberDefinition @"
[DllImport("imm32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr ImmInstallIMEW(string imeFile, string layoutText);
[DllImport("imm32.dll", CharSet=CharSet.Unicode)] public static extern int ImmGetDescription(IntPtr hkl, System.Text.StringBuilder buf, int n);
[DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadKeyboardLayout(string id, uint flags);
[DllImport("user32.dll")] public static extern int GetKeyboardLayoutList(int n, [Out] IntPtr[] list);
[DllImport("kernel32.dll")] public static extern int GetLastError();
"@
$h = [Diag.Api]::ImmInstallIMEW('C:\Windows\System32\nysrf.ime', 'nysrf Pinyin')
$e = [Diag.Api]::GetLastError()
Write-Host ("ImmInstallIMEW -> 0x{0:X}   GetLastError={1}" -f $h.ToInt64(), $e)
if ($h -ne [IntPtr]::Zero) {
  $sb = New-Object System.Text.StringBuilder 256
  [void][Diag.Api]::ImmGetDescription($h, $sb, 256)
  Write-Host ("  description: {0}" -f $sb.ToString())
  Write-Host ("  KLID of returned HKL: 0x{0:X8}" -f ((([int64]$h) -band 0xFFFFFFFF)))
}
Write-Host ""
Write-Host "  input-method list after ImmInstallIME:"
Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts' |
  Where-Object { (Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue).'IME file' } |
  ForEach-Object { Write-Host ("    {0}" -f $_.PSChildName) }
Write-Host ""
$h2 = [Diag.Api]::LoadKeyboardLayout('E0010804', 0x00000001)
Write-Host ("LoadKeyboardLayout('E0010804') in the SAME process -> 0x{0:X}  err={1}" -f $h2.ToInt64(), [Diag.Api]::GetLastError())
$buf = New-Object IntPtr[] 32
$n = [Diag.Api]::GetKeyboardLayoutList(32, $buf)
Write-Host ("  layouts now: {0}" -f $n)
for ($i = 0; $i -lt $n; $i++) { Write-Host ("    0x{0:X8}" -f (([int64]$buf[$i]) -band 0xFFFFFFFF)) }
'@
$tmp = Join-Path $env:TEMP 'nysrf-diag-ime.ps1'
Set-Content -Path $tmp -Value $inner -Encoding ASCII
$p = Start-Process powershell.exe -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',$tmp -Verb RunAs -Wait -PassThru
Write-Host "elevated exit: $($p.ExitCode)"
Write-Host ""
Write-Host "  IMM32 DLL log tail:"
$log = Join-Path $env:TEMP 'nysrf-ime64.log'
if (Test-Path $log) { Get-Content $log -Encoding UTF8 -Tail 8 | ForEach-Object { Write-Host ("    " + $_) } }
