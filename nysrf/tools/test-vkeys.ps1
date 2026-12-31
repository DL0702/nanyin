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
    public static string Cls(IntPtr h) { if (h == IntPtr.Zero) return "(null)"; var sb = new StringBuilder(256); GetClassNameW(h, sb, 256); return sb.ToString(); }
}
'@
$log = 'C:\ProgramData\nysrf\vkey-test.txt'
$L = @()
function W($m) { Write-Host $m; $script:L += $m }

$cands = @(Get-Process -Name et,wps -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) { W "FATAL: no WPS window"; $L | Out-File $log -Encoding UTF8; exit 1 }
$tgt = $cands | Where-Object { $_.MainWindowTitle -match '模板' } | Select-Object -First 1
if (-not $tgt) { $tgt = $cands[0] }
$H = $tgt.MainWindowHandle
[void][F]::ShowWindow($H, 3); Start-Sleep -Milliseconds 400
[void][F]::SetForegroundWindow($H); Start-Sleep -Milliseconds 700
W ("target pid={0} cls={1} fg={2}" -f $tgt.Id, [F]::Cls($H), [F]::Cls([F]::GetForegroundWindow()))

function TypeWord($w) {
    foreach ($ch in $w.ToCharArray()) { [F]::Tap([uint16]([int][char]::ToUpper($ch) - 32)); Start-Sleep -Milliseconds 80 }
    Start-Sleep -Milliseconds 250
    [F]::Tap([uint16]0x20)
    Start-Sleep -Milliseconds 400
    W ("  typed+committed: {0}" -f $w)
}

# 1) 打中文
TypeWord 'dianzi'
W "  [1] dianzi -> 期望「电子」"

# 2) 测试 Backspace（应该删掉一个字符）
[F]::Tap([uint16]0x08)   # VK_BACK
Start-Sleep -Milliseconds 400
W "  [2] Backspace -> 期望删掉「子」"

# 3) 测试数字键
[F]::Tap([uint16]0x35)   # VK_5
Start-Sleep -Milliseconds 300
[F]::Tap([uint16]0x36)   # VK_6
Start-Sleep -Milliseconds 300
W "  [3] digits 5 6 -> 期望出现 56"

# 4) 测试 Delete
[F]::Tap([uint16]0x2E)   # VK_DELETE
Start-Sleep -Milliseconds 300
W "  [4] Delete 已按"

# 5) 结束编辑
[F]::Tap([uint16]0x0D)   # VK_RETURN
Start-Sleep -Milliseconds 500
W "  [5] Enter 提交编辑"

W ("final fg={0}" -f [F]::Cls([F]::GetForegroundWindow()))
$L | Out-File $log -Encoding UTF8
