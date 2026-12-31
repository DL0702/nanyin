# 截图功能 E2E（真实输入注入链路）：
# 热键 Ctrl+Alt+X -> 遮罩窗口出现 -> 拖拽框选 -> 剪贴板 CF_DIB + PNG 文件
# 用法：powershell -ExecutionPolicy Bypass -File tests\shot_e2e.ps1 [-Keep]
Add-Type -Namespace N -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
[DllImport("user32.dll")] public static extern void mouse_event(uint dwFlags, int dx, int dy, uint dwData, UIntPtr dwExtraInfo);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string win);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
'@
[N.U]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

$VK_CONTROL = 0x11; $VK_MENU = 0x12; $VK_X = 0x58
$LEFTDOWN = 0x0002; $LEFTUP = 0x0004
$KEYUP = 0x0002

function Trigger-Hotkey {
  [N.U]::keybd_event($VK_CONTROL, 0, 0, [UIntPtr]::Zero)
  [N.U]::keybd_event($VK_MENU, 0, 0, [UIntPtr]::Zero)
  [N.U]::keybd_event($VK_X, 0, 0, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [N.U]::keybd_event($VK_X, 0, $KEYUP, [UIntPtr]::Zero)
  [N.U]::keybd_event($VK_MENU, 0, $KEYUP, [UIntPtr]::Zero)
  [N.U]::keybd_event($VK_CONTROL, 0, $KEYUP, [UIntPtr]::Zero)
}

# 1) 清空剪贴板并记下已有 PNG 数
Set-Clipboard -Value 'SENTINEL'
$pics = [Environment]::GetFolderPath('MyPictures')
$dir = Join-Path $pics 'nysrf截图'
$before = 0
if (Test-Path $dir) { $before = (Get-ChildItem $dir -Filter '截图_*.png' -ErrorAction SilentlyContinue | Measure-Object).Count }

# 2) 触发热键，等遮罩窗口
Trigger-Hotkey
Start-Sleep -Milliseconds 900
$h = [N.U]::FindWindowW('nysrf_capture', $null)
if ($h -eq [IntPtr]::Zero) { Write-Output 'FAIL overlay-not-found'; exit 1 }
Write-Output 'OK overlay-shown'

# 3) 拖拽框选 (300,300) -> (900,700)
$x1 = 300; $y1 = 300; $x2 = 900; $y2 = 700
[N.U]::SetCursorPos($x1, $y1) | Out-Null
Start-Sleep -Milliseconds 120
[N.U]::mouse_event($LEFTDOWN, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 120
$steps = 20
for ($i = 1; $i -le $steps; $i++) {
  $cx = $x1 + [int](($x2 - $x1) * $i / $steps)
  $cy = $y1 + [int](($y2 - $y1) * $i / $steps)
  [N.U]::SetCursorPos($cx, $cy) | Out-Null
  Start-Sleep -Milliseconds 25
}
Start-Sleep -Milliseconds 150
[N.U]::mouse_event($LEFTUP, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 900

# 4) 遮罩应已关闭
$h2 = [N.U]::FindWindowW('nysrf_capture', $null)
if ($h2 -ne [IntPtr]::Zero) { Write-Output 'FAIL overlay-still-open' } else { Write-Output 'OK overlay-closed' }

# 5) 剪贴板应为 600x400 图像
if ([System.Windows.Forms.Clipboard]::ContainsImage()) {
  $img = [System.Windows.Forms.Clipboard]::GetImage()
  Write-Output ("OK clipboard image {0}x{1}" -f $img.Width, $img.Height)
  $img.Dispose()
} else {
  Write-Output 'FAIL clipboard-no-image'
}

# 6) PNG 文件应新增一个
$after = 0
$newest = $null
if (Test-Path $dir) {
  $files = Get-ChildItem $dir -Filter '截图_*.png' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime
  $after = ($files | Measure-Object).Count
  $newest = $files | Select-Object -Last 1
}
Write-Output ("PNG count {0} -> {1}" -f $before, $after)
if ($newest) {
  $im = [System.Drawing.Image]::FromFile($newest.FullName)
  Write-Output ("OK saved {0} {1}x{2}" -f $newest.Name, $im.Width, $im.Height)
  $im.Dispose()
} else {
  Write-Output 'FAIL no-png-saved'
}
