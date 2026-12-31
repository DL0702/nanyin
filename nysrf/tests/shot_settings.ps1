# 设置窗「属性设置」页交互验证（新版式：输出形态+状态栏+截图 三组）：
# WM_COMMAND 打开设置 -> PostMessage 点击导航/控件 -> 注册表断言 -> PrintWindow 截图
# 坐标按 880x760 窗口、M=8、CX=164、CW=684 的布局硬编码。
Add-Type -Namespace N -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, UIntPtr wp, IntPtr lp);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
[DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
public struct RECT { public int L, T, R, B; }
'@
[N.U]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing

function Find-ClassWindow([string]$cls) {
  $script:found = [IntPtr]::Zero
  $cb = {
    param($h, $l)
    $sb = New-Object System.Text.StringBuilder 256
    [N.U]::GetClassNameW($h, $sb, 256) | Out-Null
    if ($sb.ToString() -eq $cls) { $script:found = $h; return $false }
    return $true
  }
  [N.U]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
  return $script:found
}
function Click-Client([IntPtr]$wnd, [int]$x, [int]$y) {
  $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
  [N.U]::PostMessageW($wnd, 0x0202, [UIntPtr]::Zero, $lp) | Out-Null  # WM_LBUTTONUP
  Start-Sleep -Milliseconds 300
}
function Shot-Window([IntPtr]$wnd, [string]$out) {
  $r = New-Object N.U+RECT
  [N.U]::GetWindowRect($wnd, [ref]$r) | Out-Null
  $w = $r.R - $r.L; $h = $r.B - $r.T
  $bmp = New-Object System.Drawing.Bitmap($w, $h)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [N.U]::PrintWindow($wnd, $hdc, 2) | Out-Null
  $g.ReleaseHdc($hdc)
  $g.Dispose()
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Output "shot $out"
}
function RegVal([string]$name) {
  (Get-ItemProperty -Path 'HKCU:\Software\nysrf' -Name $name -ErrorAction SilentlyContinue).$name
}

$main = Find-ClassWindow 'nysrf_main'
if ($main -eq [IntPtr]::Zero) { Write-Output 'FAIL no-main-window'; exit 1 }
[N.U]::PostMessageW($main, 0x0111, (New-Object System.UIntPtr 500), [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 900
$set = Find-ClassWindow 'nysrf_settings'
if ($set -eq [IntPtr]::Zero) { Write-Output 'FAIL no-settings-window'; exit 1 }

Shot-Window $set (Join-Path $env:TEMP 'nysrf-settings-p1.png')
Click-Client $set 74 180   # 左侧导航「属性设置」
Shot-Window $set (Join-Path $env:TEMP 'nysrf-settings-p2.png')

# 简体/繁体（繁体段中心 798,96）
Click-Client $set 798 96
Write-Output ("Traditional after 繁体 = {0}" -f (RegVal 'Traditional'))
Click-Client $set 698 96
Write-Output ("Traditional after 简体 = {0}" -f (RegVal 'Traditional'))

# 半角/全角（全角段 798,152）
Click-Client $set 798 152
Write-Output ("FullWidth after 全角 = {0}" -f (RegVal 'FullWidth'))
Click-Client $set 698 152
Write-Output ("FullWidth after 半角 = {0}" -f (RegVal 'FullWidth'))

# 中文/英文（英文段 798,208）
Click-Client $set 798 208
Write-Output ("DefaultEnglish after 英文 = {0}" -f (RegVal 'DefaultEnglish'))
Click-Client $set 698 208
Write-Output ("DefaultEnglish after 中文 = {0}" -f (RegVal 'DefaultEnglish'))

# 隐藏状态栏（825,264）：开->关->开（参考图默认开）
Click-Client $set 825 264
Write-Output ("StatusHidden toggle-off = {0}" -f (RegVal 'StatusHidden'))
Click-Client $set 825 264
Write-Output ("StatusHidden toggle-on  = {0}" -f (RegVal 'StatusHidden'))

# 指示器/嵌入（825,308 / 825,356）
Click-Client $set 825 308
Write-Output ("ImeIndicator = {0}" -f (RegVal 'ImeIndicator'))
Click-Client $set 825 308
Click-Client $set 825 356
Write-Output ("StatusDocked = {0}" -f (RegVal 'StatusDocked'))
Click-Client $set 825 356

# 全屏隐藏（825,404）：隐藏状态栏开着时应为禁用（点了也不写注册表）
Click-Client $set 825 404
$fsv = RegVal 'HideFullscreen'
Write-Output ("HideFullscreen while disabled = {0} (期望空)" -f $fsv)

# 截图组：总开关 825,510；快捷键段1 650,566；自动保存 825,622
Click-Client $set 825 510
Write-Output ("Screenshot off = {0}" -f (RegVal 'Screenshot'))
Click-Client $set 650 566
Write-Output ("ShotHotkey seg2 = {0} (期望空/不变，开关关时禁用)" -f (RegVal 'ShotHotkey'))
Click-Client $set 825 510
Write-Output ("Screenshot on  = {0}" -f (RegVal 'Screenshot'))
Click-Client $set 650 566
Write-Output ("ShotHotkey seg2 = {0}" -f (RegVal 'ShotHotkey'))
Click-Client $set 518 566
Write-Output ("ShotHotkey seg1 = {0}" -f (RegVal 'ShotHotkey'))
Click-Client $set 825 622
Write-Output ("ShotSave off = {0}" -f (RegVal 'ShotSave'))
Click-Client $set 825 622
Write-Output ("ShotSave on  = {0}" -f (RegVal 'ShotSave'))

# 关闭截图后热键应失效
Click-Client $set 825 510
[N.U]::keybd_event(0x11,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x58,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[N.U]::keybd_event(0x58,0,2,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,2,[UIntPtr]::Zero); [N.U]::keybd_event(0x11,0,2,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 800
if ((Find-ClassWindow 'nysrf_capture') -eq [IntPtr]::Zero) { Write-Output 'OK hotkey-dead-when-disabled' } else { Write-Output 'FAIL hotkey-still-works' }

# 恢复：截图开（重试兜底）
$try = 0
while ((RegVal 'Screenshot') -ne 1 -and $try -lt 3) {
  $set = Find-ClassWindow 'nysrf_settings'
  if ($set -eq [IntPtr]::Zero) {
    $main = Find-ClassWindow 'nysrf_main'
    [N.U]::PostMessageW($main, 0x0111, (New-Object System.UIntPtr 500), [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 900
    $set = Find-ClassWindow 'nysrf_settings'
    if ($set -eq [IntPtr]::Zero) { $try++; continue }
    Click-Client $set 74 180
  }
  Click-Client $set 825 510
  $try++
}
Write-Output ("Screenshot restored = {0}" -f (RegVal 'Screenshot'))
[N.U]::PostMessageW($set, 0x0010, [UIntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Write-Output 'done'
