# deploy-and-test-ime.ps1 - deploy the new IME DLLs and immediately test installation.
#
# One elevation prompt does everything:
#   1) copy nysrf64.ime -> System32\nysrf.ime, nysrf32.ime -> SysWOW64\nysrf.ime
#   2) ImmInstallIMEW()  -> report returned HKL and GetLastError
#   3) LoadKeyboardLayout() on the returned KLID and on E0010804
#   4) dump the registry entries that carry an "IME file" value
# Results go to %TEMP%\nysrf-deploy-test-out.txt so the caller can read them
# (Start-Process -Verb RunAs does not capture the child's stdout).
#
# Keep ASCII-only.
$out = Join-Path $env:TEMP 'nysrf-deploy-test-out.txt'
Remove-Item $out -Force -ErrorAction SilentlyContinue

$src64 = 'G:\nysrf\build\Release\nysrf64.ime'
$src32 = 'G:\nysrf\build32\Release\nysrf32.ime'

$inner = @'
$out = Join-Path $env:TEMP 'nysrf-deploy-test-out.txt'
function W($m) { Add-Content -Path $out -Value $m -Encoding UTF8 }
$ErrorActionPreference = 'Continue'
Add-Type -Namespace D -Name Api -MemberDefinition @"
[DllImport("imm32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr ImmInstallIMEW(string imeFile, string layoutText);
[DllImport("imm32.dll", CharSet=CharSet.Unicode)] public static extern int ImmGetDescription(IntPtr hkl, System.Text.StringBuilder buf, int n);
[DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadKeyboardLayout(string id, uint flags);
[DllImport("user32.dll")] public static extern int GetKeyboardLayoutList(int n, [Out] IntPtr[] list);
[DllImport("kernel32.dll")] public static extern int GetLastError();
"@
W ("elevated: " + ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator))

# --- 1) deploy ---
Copy-Item 'G:\nysrf\build\Release\nysrf64.ime' 'C:\Windows\System32\nysrf.ime' -Force
W ("deployed System32: " + (Get-Item 'C:\Windows\System32\nysrf.ime').Length + "B  ver=" + (Get-Item 'C:\Windows\System32\nysrf.ime').VersionInfo.FileVersion)
if (Test-Path 'G:\nysrf\build32\Release\nysrf32.ime') {
  Copy-Item 'G:\nysrf\build32\Release\nysrf32.ime' 'C:\Windows\SysWOW64\nysrf.ime' -Force
  W ("deployed SysWOW64: " + (Get-Item 'C:\Windows\SysWOW64\nysrf.ime').Length + "B  ver=" + (Get-Item 'C:\Windows\SysWOW64\nysrf.ime').VersionInfo.FileVersion)
}

# --- 2) ImmInstallIME ---
$h = [D.Api]::ImmInstallIMEW('C:\Windows\System32\nysrf.ime', 'nysrf Pinyin')
$e = [D.Api]::GetLastError()
W ("ImmInstallIMEW -> 0x{0:X}   GetLastError={1}" -f $h.ToInt64(), $e)
$klid = $null
if ($h -ne [IntPtr]::Zero) {
  $sb = New-Object System.Text.StringBuilder 256
  [void][D.Api]::ImmGetDescription($h, $sb, 256)
  $klid = '{0:X8}' -f ((([int64]$h) -band 0xFFFFFFFF))
  W ("  description = '{0}'" -f $sb.ToString())
  W ("  KLID from HKL = {0}" -f $klid)
}

# --- 3) LoadKeyboardLayout ---
foreach ($k in @($klid, 'E0010804')) {
  if (-not $k) { continue }
  $x = [D.Api]::LoadKeyboardLayout($k, 0x00000001)
  W ("LoadKeyboardLayout({0}) -> 0x{1:X}  err={2}  {3}" -f $k, $x.ToInt64(), [D.Api]::GetLastError(), $(if ($x -ne [IntPtr]::Zero) {'OK'} else {'FAIL'}))
}
$buf = New-Object IntPtr[] 32
$n = [D.Api]::GetKeyboardLayoutList(32, $buf)
W ("layouts now: {0}" -f $n)
for ($i = 0; $i -lt $n; $i++) { W ("  0x{0:X8}" -f ((([int64]$buf[$i]) -band 0xFFFFFFFF))) }

# --- 4) registry ---
W ""
W "Keyboard Layouts entries carrying an IME file:"
Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts' | ForEach-Object {
  $p = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
  if ($p.'IME file') { W ("  {0} : IME={1} Text={2}" -f $_.PSChildName, $p.'IME file', $p.'Layout Text') }
}
W "done"
'@

$tmp = Join-Path $env:TEMP 'nysrf-deploy-test-inner.ps1'
Set-Content -Path $tmp -Value $inner -Encoding ASCII
$p = Start-Process powershell.exe -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',$tmp -Verb RunAs -Wait -PassThru
Write-Host "elevated exit: $($p.ExitCode)"
Write-Host ""
if (Test-Path $out) { Get-Content $out -Encoding UTF8 | ForEach-Object { Write-Host ("  " + $_) } } else { Write-Host "  (no output)" }
