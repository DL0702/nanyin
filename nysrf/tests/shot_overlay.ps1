# 遮罩中途视觉验证：触发热键 -> 拖到一半 -> 截屏幕区域存 PNG -> 松开完成
Add-Type -Namespace N -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
[DllImport("user32.dll")] public static extern void mouse_event(uint dwFlags, int dx, int dy, uint dwData, UIntPtr dwExtraInfo);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string win);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
'@
[N.U]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing

function Trigger-Hotkey {
  [N.U]::keybd_event(0x11,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x58,0,0,[UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [N.U]::keybd_event(0x58,0,2,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,2,[UIntPtr]::Zero); [N.U]::keybd_event(0x11,0,2,[UIntPtr]::Zero)
}
Trigger-Hotkey
Start-Sleep -Milliseconds 900
if ([N.U]::FindWindowW('nysrf_capture', $null) -eq [IntPtr]::Zero) { Write-Output 'FAIL overlay-not-found'; exit 1 }

$x1 = 400; $y1 = 300; $x2 = 1200; $y2 = 800
[N.U]::SetCursorPos($x1, $y1) | Out-Null; Start-Sleep -Milliseconds 120
[N.U]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 120
$steps = 18
for ($i = 1; $i -le $steps; $i++) {
  [N.U]::SetCursorPos(($x1 + [int](($x2-$x1)*$i/$steps)), ($y1 + [int](($y2-$y1)*$i/$steps))) | Out-Null
  Start-Sleep -Milliseconds 25
}
Start-Sleep -Milliseconds 250
# 拖拽中途截屏：应看到框外压暗 + 强调色边框 + 尺寸徽标 + 顶部提示
$rc = New-Object System.Drawing.Rectangle(300, 200, 1100, 800)
$bmp = New-Object System.Drawing.Bitmap($rc.Width, $rc.Height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($rc.Location, [System.Drawing.Point]::Empty, $rc.Size)
$g.Dispose()
$out = Join-Path $env:TEMP 'nysrf-overlay.png'
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "saved $out"
[N.U]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 700
if ([N.U]::FindWindowW('nysrf_capture', $null) -eq [IntPtr]::Zero) { Write-Output 'OK finished' } else { Write-Output 'FAIL still-open' }
