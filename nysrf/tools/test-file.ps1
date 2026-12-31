Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class U {
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
    [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SendInputM(uint n, MINPUT[] i, int cb);
    [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SendInputK(uint n, KINPUT[] i, int cb);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct MINPUT { public uint type; public int dx, dy; public uint mouseData, dwFlags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] public struct KINPUT { public uint type; public ushort wVk, wScan; public uint dwFlags, time; public IntPtr extra; }
    public static void DblClick(int x, int y) {
        SetCursorPos(x, y); System.Threading.Thread.Sleep(150);
        for (int i = 0; i < 2; i++) {
            MINPUT[] d = new MINPUT[1];
            d[0].type = 0; d[0].dwFlags = 0x0002;
            SendInputM(1, d, Marshal.SizeOf(typeof(MINPUT)));
            System.Threading.Thread.Sleep(25);
            d[0].dwFlags = 0x0004;
            SendInputM(1, d, Marshal.SizeOf(typeof(MINPUT)));
            System.Threading.Thread.Sleep(35);
        }
    }
    public static void Tap(ushort vk) {
        KINPUT[] a = new KINPUT[2];
        a[0].type = 1; a[0].wVk = vk;
        a[1].type = 1; a[1].wVk = vk; a[1].dwFlags = 2;
        SendInputK(2, a, Marshal.SizeOf(typeof(KINPUT)));
    }
}
'@

$out = 'C:\ProgramData\nysrf\file-test.txt'
$script:LINES = @()
function W([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    $script:LINES += $line
}
function HB {
    $hb = 'C:\ProgramData\nysrf\heartbeat.txt'
    if (Test-Path $hb) { return (Get-Content $hb -Encoding Unicode -EA SilentlyContinue | Select-Object -Last 1) }
    return '(none)'
}

$file = 'C:\Users\dl\Desktop\物资导入模板(111).xlsx'
if (-not (Test-Path $file)) { W "file missing: $file"; exit 1 }

# 用 WPS 打开这个文件（新进程会加载最新 DLL）
$et = (Get-ChildItem 'D:\WPS Office','C:\Program Files\WPS Office' -Recurse -Filter et.exe -EA SilentlyContinue | Select-Object -First 1).FullName
W "opening $file with $et"
Start-Process $et -ArgumentList "`"$file`"" -EA SilentlyContinue | Out-Null
Start-Sleep -Seconds 12

$cands = @(Get-Process -Name et,wps -EA SilentlyContinue |
           Where-Object { $_.MainWindowHandle -ne 0 -and $_.MainWindowTitle -match '111' } |
           Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) {
    $cands = @(Get-Process -Name et,wps -EA SilentlyContinue |
               Where-Object { $_.MainWindowHandle -ne 0 } | Sort-Object StartTime -Descending)
}
if ($cands.Count -eq 0) { W "FATAL: no WPS window"; $script:LINES | Out-File $out -Encoding UTF8; exit 1 }
$H = $cands[0].MainWindowHandle
$P = $cands[0].Id
W ("target: pid={0} hwnd=0x{1:X} title=[{2}]" -f $P, $H, $cands[0].MainWindowTitle)

[void][U]::ShowWindow($H, 3)
Start-Sleep -Milliseconds 900
[void][U]::SetForegroundWindow($H)
Start-Sleep -Milliseconds 1200

$r = New-Object U+RECT
[void][U]::GetWindowRect($H, [ref]$r)
W ("rect L={0} T={1} R={2} B={3}" -f $r.L, $r.T, $r.R, $r.B)

# 先试找到一个空单元格区域（表格中部靠下，通常是数据区）
$cx = [int]($r.L + ($r.R - $r.L) * 0.45)
$cy = [int]($r.T + ($r.B - $r.T) * 0.72)
W ("double-click at ({0},{1})" -f $cx, $cy)
[U]::DblClick($cx, $cy)
Start-Sleep -Milliseconds 1000
W ("after dblclick: hung={0}  heartbeat={1}" -f [U]::IsHungAppWindow($H), (HB))

# 打字，每次后都记一次心跳，看 keys 是否在涨
$words = @('nihao','shifou','zhao','women','gongzuo','xiexie','zhongguo','dianzi','baocun','tongzhi')
$prevKeys = ''
$issues = 0
for ($i = 0; $i -lt $words.Count; $i++) {
    $w = $words[$i]
    foreach ($ch in $w.ToCharArray()) {
        [U]::Tap([uint16]([int][char]::ToUpper($ch) - 32))
        Start-Sleep -Milliseconds 60
    }
    Start-Sleep -Milliseconds 250
    [U]::Tap([uint16]0x20)
    Start-Sleep -Milliseconds 350

    $hung = [U]::IsHungAppWindow($H)
    $hbl = HB
    $keys = if ($hbl -match 'keys=(\d+)') { [int]$Matches[1] } else { -1 }
    $adv = if ($hbl -match 'advised=(\d)') { $Matches[1] } else { '?' }
    $p1 = Get-Process -Id $P -EA SilentlyContinue
    $alive = if ($p1) { 'alive' } else { 'DIED' }
    W ("  [{0}] {1,-10} hung={2} {3} keys={4} advised={5}" -f $i, $w, $hung, $alive, $keys, $adv)
    if ($hung -or -not $p1) { $issues++ }
}
W ("issues: {0}" -f $issues)
$pEnd = Get-Process -Id $P -EA SilentlyContinue
if ($pEnd) { W ("WPS: responding={0} cpu={1:N1}s threads={2}" -f $pEnd.Responding, $pEnd.CPU, $pEnd.Threads.Count) }
$eng = Get-Process nysrf_server -EA SilentlyContinue
if ($eng) { $eng.Refresh(); W ("engine: threads={0} cpu={1:N1}s" -f $eng.Threads.Count, $eng.CPU) }
W "===== done ====="
$script:LINES | Out-File $out -Encoding UTF8
Write-Host ""
Write-Host "result: $out" -ForegroundColor Cyan
