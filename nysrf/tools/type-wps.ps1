Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public class F {
    [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SendK(uint n, KI[] i, int cb);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [StructLayout(LayoutKind.Sequential)]
    public struct KI { public uint type; public ushort wVk, wScan; public uint dwFlags, time; public IntPtr extra; }
    public static void Tap(ushort vk) {
        KI[] a = new KI[2];
        a[0].type = 1; a[0].wVk = vk;
        a[1].type = 1; a[1].wVk = vk; a[1].dwFlags = 2;
        SendK(2, a, Marshal.SizeOf(typeof(KI)));
    }
    public static string Cls(IntPtr h) {
        if (h == IntPtr.Zero) return "(null)";
        var sb = new StringBuilder(256);
        GetClassNameW(h, sb, 256);
        return sb.ToString();
    }
}
'@

# 找 WPS 的主窗口（用 .NET 的直接属性，不用 EnumWindows 回调，避免作用域坑）
$cands = @(Get-Process -Name et,wps -ErrorAction SilentlyContinue |
           Where-Object { $_.MainWindowHandle -ne 0 } |
           Sort-Object StartTime -Descending)
Write-Host ("找到 {0} 个 WPS 窗口" -f $cands.Count)
foreach ($c in $cands) {
    Write-Host ("  {0} pid={1} hwnd=0x{2:X} cls={3} title=[{4}]" -f $c.Name, $c.Id, $c.MainWindowHandle, [F]::Cls($c.MainWindowHandle), $c.MainWindowTitle)
}
if ($cands.Count -eq 0) { Write-Host "FATAL: 没有 WPS 窗口"; exit 1 }

# 优先选标题里带 .xlsx 的那个
$tgt = $cands | Where-Object { $_.MainWindowTitle -match 'xlsx|Xlsx|模板' } | Select-Object -First 1
if (-not $tgt) { $tgt = $cands[0] }
$H = $tgt.MainWindowHandle

# 强制前台
[void][F]::ShowWindow($H, 3)
Start-Sleep -Milliseconds 500
[void][F]::SetForegroundWindow($H)
Start-Sleep -Milliseconds 800
Write-Host ("目标 pid={0} hwnd=0x{1:X}" -f $tgt.Id, $H)
Write-Host ("fg 现在 = 0x{0:X}  cls={1}" -f [F]::GetForegroundWindow(), [F]::Cls([F]::GetForegroundWindow()))

# 先清空心跳，便于判断这次有没有按键进来
Remove-Item 'C:\ProgramData\nysrf\heartbeat.txt' -Force -ErrorAction SilentlyContinue

# 打字
foreach ($ch in 'dianzi'.ToCharArray()) {
    [F]::Tap([uint16]([int][char]::ToUpper($ch) - 32))
    Start-Sleep -Milliseconds 90
}
Start-Sleep -Milliseconds 400
Write-Host "打完 dianzi"
$hb1 = 'C:\ProgramData\nysrf\heartbeat.txt'
if (Test-Path $hb1) {
    Write-Host ("心跳(打字后): " + ((Get-Content $hb1 -Encoding Unicode -ErrorAction SilentlyContinue) -join ' | '))
} else {
    Write-Host "心跳(打字后): 没有生成 -> 引擎/DLL 没收到键"
}

# 空格提交
[F]::Tap([uint16]0x20)
Start-Sleep -Milliseconds 500
Write-Host "空格提交完成"
if (Test-Path $hb1) {
    Write-Host ("心跳(提交后): " + ((Get-Content $hb1 -Encoding Unicode -ErrorAction SilentlyContinue) -join ' | '))
}
Write-Host ("fg 结束 = 0x{0:X} cls={1}" -f [F]::GetForegroundWindow(), [F]::Cls([F]::GetForegroundWindow()))
