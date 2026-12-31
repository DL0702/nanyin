Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class K {
    [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SendInputK(uint n, KINPUT[] i, int cb);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    public delegate bool EnumProc(IntPtr h, IntPtr p);
    [StructLayout(LayoutKind.Sequential)]
    public struct KINPUT { public uint type; public ushort wVk, wScan; public uint dwFlags, time; public IntPtr extra; }
    public static void Tap(ushort vk) {
        KINPUT[] a = new KINPUT[2];
        a[0].type = 1; a[0].wVk = vk;
        a[1].type = 1; a[1].wVk = vk; a[1].dwFlags = 2;
        SendInputK(2, a, Marshal.SizeOf(typeof(KINPUT)));
    }
    public static IntPtr FindWps() {
        IntPtr found = IntPtr.Zero;
        EnumWindows((h, p) => {
            if (!IsWindowVisible(h)) return true;
            var sb = new System.Text.StringBuilder(256);
            GetClassNameW(h, sb, 256);
            string c = sb.ToString();
            if (c == "XLMAIN" || c == "OpusApp") { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
'@
$word = $env:TYPEWORD
if ([string]::IsNullOrWhiteSpace($word)) { $word = 'dianzi' }

# 关键：先强制把 WPS 窗口置前台 —— 否则 SendInput 会打进别的地方
$wps = [K]::FindWps()
Write-Host ("wps hwnd=0x{0:X}  fg before=0x{1:X}" -f $wps, [K]::GetForegroundWindow())
if ($wps -ne [IntPtr]::Zero) {
    [void][K]::SetForegroundWindow($wps)
    Start-Sleep -Milliseconds 700
}
Write-Host ("fg after=0x{0:X}   typing '{1}'" -f [K]::GetForegroundWindow(), $word)

foreach ($ch in $word.ToCharArray()) {
    [K]::Tap([uint16]([int][char]::ToUpper($ch) - 32))
    Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 250
[K]::Tap([uint16]0x20)     # space commits
Start-Sleep -Milliseconds 350
Write-Host 'done'
