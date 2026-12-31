# 打开设置窗并截「外观」页（默认页）— 验证皮肤卡新样式
Add-Type -Namespace NS -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, UIntPtr wp, IntPtr lp);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
public struct RECT { public int L, T, R, B; }
'@
[NS.U]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing
function Find-ClassWindow([string]$cls) {
  $script:found = [IntPtr]::Zero
  $cb = { param($h,$l); $sb=New-Object System.Text.StringBuilder 256
    [NS.U]::GetClassNameW($h,$sb,256)|Out-Null
    if($sb.ToString() -eq $cls){$script:found=$h;return $false}; return $true }
  [NS.U]::EnumWindows($cb,[IntPtr]::Zero)|Out-Null; return $script:found
}
function Shot-Window([IntPtr]$wnd,[string]$out){
  $r=New-Object NS.U+RECT; [NS.U]::GetWindowRect($wnd,[ref]$r)|Out-Null
  $w=$r.R-$r.L; $h=$r.B-$r.T
  $bmp=New-Object System.Drawing.Bitmap($w,$h)
  $g=[System.Drawing.Graphics]::FromImage($bmp); $hdc=$g.GetHdc()
  [NS.U]::PrintWindow($wnd,$hdc,2)|Out-Null
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($out,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output "shot $out ($w x $h)"
}
$main=Find-ClassWindow 'nysrf_main'
if($main -eq [IntPtr]::Zero){Write-Output 'FAIL no-main-window';exit 1}
[NS.U]::PostMessageW($main,0x0111,(New-Object System.UIntPtr 500),[IntPtr]::Zero)|Out-Null
Start-Sleep -Milliseconds 900
$set=Find-ClassWindow 'nysrf_settings'
if($set -eq [IntPtr]::Zero){Write-Output 'FAIL no-settings-window';exit 1}
Shot-Window $set (Join-Path $env:TEMP 'nysrf-settings-appearance.png')
[NS.U]::PostMessageW($set,0x0010,[UIntPtr]::Zero,[IntPtr]::Zero)|Out-Null
Write-Output 'done'
