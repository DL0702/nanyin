# probe-install-ime.ps1 - call ImmInstallIMEW elevated and WRITE ITS RESULT TO A FILE.
#
# The previous attempt lost the output because Start-Process -Verb RunAs opens a new console
# whose stdout is not captured. This version makes the elevated child write everything to
# %TEMP%\nysrf-install-ime-out.txt, which the caller then reads.
#
# Keep ASCII-only (PowerShell 5.1 decodes BOM-less .ps1 as ANSI).
$out = Join-Path $env:TEMP 'nysrf-install-ime-out.txt'
Remove-Item $out -Force -ErrorAction SilentlyContinue

$inner = @'
$out = Join-Path $env:TEMP 'nysrf-install-ime-out.txt'
function W($m) { Add-Content -Path $out -Value $m -Encoding UTF8 }
$ErrorActionPreference = 'Continue'
Add-Type -Namespace P -Name Api -MemberDefinition @"
[DllImport("imm32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr ImmInstallIMEW(string imeFile, string layoutText);
[DllImport("imm32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr ImmInstallIME(string imeFile, string layoutText);
[DllImport("imm32.dll", CharSet=CharSet.Unicode)] public static extern int ImmGetDescription(IntPtr hkl, System.Text.StringBuilder buf, int n);
[DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadKeyboardLayout(string id, uint flags);
[DllImport("user32.dll")] public static extern int GetKeyboardLayoutList(int n, [Out] IntPtr[] list);
[DllImport("kernel32.dll")] public static extern int GetLastError();
[DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern bool GetFileVersionInfoSize(string f, out uint h);
"@
W ("elevated? " + ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator))
W ("ime file exists: " + (Test-Path 'C:\Windows\System32\nysrf.ime'))

# W (ANSI) variant first - the .ime contract is ANSI-based
$h1 = [P.Api]::ImmInstallIME('C:\Windows\System32\nysrf.ime', 'nysrf Pinyin A')
$e1 = [P.Api]::GetLastError()
W ("ImmInstallIME  (A) -> 0x{0:X}  GetLastError={1}" -f $h1.ToInt64(), $e1)

$h2 = [P.Api]::ImmInstallIMEW('C:\Windows\System32\nysrf.ime', 'nysrf Pinyin W')
$e2 = [P.Api]::GetLastError()
W ("ImmInstallIMEW (W) -> 0x{0:X}  GetLastError={1}" -f $h2.ToInt64(), $e2)

foreach ($pair in @(@('A',$h1), @('W',$h2))) {
  $tag = $pair[0]; $h = $pair[1]
  if ($h -ne [IntPtr]::Zero) {
    $sb = New-Object System.Text.StringBuilder 256
    [void][P.Api]::ImmGetDescription($h, $sb, 256)
    W ("  description[{0}] = '{1}'  hkl32=0x{2:X8}" -f $tag, $sb.ToString(), ((([int64]$h) -band 0xFFFFFFFF)))
  }
}

W ""
W "Keyboard Layouts entries with IME file now:"
Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts' | ForEach-Object {
  $p = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
  if ($p.'IME file') { W ("  {0} : IME={1} Text={2}" -f $_.PSChildName, $p.'IME file', $p.'Layout Text') }
}
W ""
foreach ($k in @('E0010804','E0020804','E00A0804')) {
  $h = [P.Api]::LoadKeyboardLayout($k, 0x00000001)
  W ("LoadKeyboardLayout({0}) -> 0x{1:X}  err={2}" -f $k, $h.ToInt64(), [P.Api]::GetLastError())
}
$buf = New-Object IntPtr[] 32
$n = [P.Api]::GetKeyboardLayoutList(32, $buf)
W ("layouts now: {0}" -f $n)
for ($i = 0; $i -lt $n; $i++) { W ("  0x{0:X8}" -f ((([int64]$buf[$i]) -band 0xFFFFFFFF))) }
W "done"
'@

$tmp = Join-Path $env:TEMP 'nysrf-probe-install-inner.ps1'
Set-Content -Path $tmp -Value $inner -Encoding ASCII
$p = Start-Process powershell.exe -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',$tmp -Verb RunAs -Wait -PassThru
Write-Host "elevated exit: $($p.ExitCode)"
Write-Host ""
Write-Host "--- elevated output ($out) ---"
if (Test-Path $out) { Get-Content $out -Encoding UTF8 | ForEach-Object { Write-Host ("  " + $_) } } else { Write-Host "  (no output file)" }
