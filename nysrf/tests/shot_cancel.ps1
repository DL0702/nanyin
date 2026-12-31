# 截图取消/双击全屏路径：Esc 取消 / 单击取消 / 双击全屏
Add-Type -Namespace N -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
[DllImport("user32.dll")] public static extern void mouse_event(uint dwFlags, int dx, int dy, uint dwData, UIntPtr dwExtraInfo);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string win);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern uint GetDoubleClickTime();
'@
[N.U]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Windows.Forms

$KEYUP = 0x0002; $LEFTDOWN = 0x0002; $LEFTUP = 0x0004
function Trigger-Hotkey {
  [N.U]::keybd_event(0x11,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,0,[UIntPtr]::Zero); [N.U]::keybd_event(0x58,0,0,[UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [N.U]::keybd_event(0x58,0,$KEYUP,[UIntPtr]::Zero); [N.U]::keybd_event(0x12,0,$KEYUP,[UIntPtr]::Zero); [N.U]::keybd_event(0x11,0,$KEYUP,[UIntPtr]::Zero)
}
function Overlay-Open { [N.U]::FindWindowW('nysrf_capture', $null) -ne [IntPtr]::Zero }

# --- 1) Esc 取消 ---
Set-Clipboard -Value 'ESC-TEST'
Trigger-Hotkey; Start-Sleep -Milliseconds 800
if (-not (Overlay-Open)) { Write-Output 'FAIL esc overlay-not-open'; exit 1 }
[N.U]::keybd_event(0x1B,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [N.U]::keybd_event(0x1B,0,$KEYUP,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (Overlay-Open) { Write-Output 'FAIL esc overlay-still-open' } else { Write-Output 'OK esc-cancel' }
if ([System.Windows.Forms.Clipboard]::ContainsImage()) { Write-Output 'FAIL esc clipboard-changed' } else { Write-Output 'OK esc clipboard-untouched' }

# --- 2) 单击取消（down+up 不拖拽，等双击间隔超时） ---
Trigger-Hotkey; Start-Sleep -Milliseconds 800
if (-not (Overlay-Open)) { Write-Output 'FAIL click overlay-not-open'; exit 1 }
[N.U]::SetCursorPos(700, 500) | Out-Null; Start-Sleep -Milliseconds 100
[N.U]::mouse_event($LEFTDOWN,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[N.U]::mouse_event($LEFTUP,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds ([int]([N.U]::GetDoubleClickTime()) + 400)
if (Overlay-Open) { Write-Output 'FAIL click overlay-still-open' } else { Write-Output 'OK click-cancel' }

# --- 3) 双击全屏 ---
Set-Clipboard -Value 'DBL-TEST'
Trigger-Hotkey; Start-Sleep -Milliseconds 800
if (-not (Overlay-Open)) { Write-Output 'FAIL dbl overlay-not-open'; exit 1 }
[N.U]::SetCursorPos(700, 500) | Out-Null; Start-Sleep -Milliseconds 100
[N.U]::mouse_event($LEFTDOWN,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
[N.U]::mouse_event($LEFTUP,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[N.U]::mouse_event($LEFTDOWN,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
[N.U]::mouse_event($LEFTUP,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 900
if (Overlay-Open) { Write-Output 'FAIL dbl overlay-still-open' }
if ([System.Windows.Forms.Clipboard]::ContainsImage()) {
  $img = [System.Windows.Forms.Clipboard]::GetImage()
  Write-Output ("OK dblclick fullscreen {0}x{1}" -f $img.Width, $img.Height)
  $img.Dispose()
} else { Write-Output 'FAIL dbl clipboard-no-image' }
