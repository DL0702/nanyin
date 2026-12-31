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
        SetCursorPos(x, y);
        System.Threading.Thread.Sleep(150);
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
    public static void AltTab() {
        // hold alt, tap tab, release
        KINPUT[] a = new KINPUT[4];
        a[0].type = 1; a[0].wVk = 0x12;                 // ALT down
        a[1].type = 1; a[1].wVk = 0x09;                 // TAB down
        a[2].type = 1; a[2].wVk = 0x09; a[2].dwFlags = 2; // TAB up
        a[3].type = 1; a[3].wVk = 0x12; a[3].dwFlags = 2; // ALT up
        SendInputK(4, a, Marshal.SizeOf(typeof(KINPUT)));
    }
}
'@

$out = 'C:\ProgramData\nysrf\keysink-test.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'
$script:LINES = @()
function W([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    $script:LINES += $line
}

# ---- launch a fresh WPS spreadsheet so it loads the CURRENT dll ----
$et = 'D:\WPS Office\12.1.0.29690\office6\et.exe'
if (-not (Test-Path $et)) {
    $found = Get-ChildItem 'D:\WPS Office','C:\Program Files\WPS Office' -Recurse -Filter et.exe -EA SilentlyContinue | Select-Object -First 1
    if ($found) { $et = $found.FullName }
}
W "et.exe = $et"
$before = @(Get-Process -Name et,wps -EA SilentlyContinue | Select-Object -ExpandProperty Id)
Start-Process $et -EA SilentlyContinue | Out-Null
Start-Sleep -Seconds 9

# find the new window
$cands = @(Get-Process -Name et,wps -EA SilentlyContinue |
           Where-Object { $_.MainWindowHandle -ne 0 -and $before -notcontains $_.Id } |
           Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) {
    $cands = @(Get-Process -Name et,wps -EA SilentlyContinue |
               Where-Object { $_.MainWindowHandle -ne 0 } | Sort-Object StartTime -Descending)
}
if ($cands.Count -eq 0) { W "FATAL: no WPS window"; $script:LINES | Out-File $out -Encoding UTF8; exit 1 }

$H = $cands[0].MainWindowHandle
$P = $cands[0].Id
W ("target: {0} pid={1} hwnd=0x{2:X} title=[{3}]" -f $cands[0].Name, $P, $H, $cands[0].MainWindowTitle)

[void][U]::ShowWindow($H, 3)
Start-Sleep -Milliseconds 800
[void][U]::SetForegroundWindow($H)
Start-Sleep -Milliseconds 900

$r = New-Object U+RECT
[void][U]::GetWindowRect($H, [ref]$r)
$cx = [int]($r.L + ($r.R - $r.L) * 0.45)
$cy = [int]($r.T + ($r.B - $r.T) * 0.62)
W ("double-click cell at ({0},{1})" -f $cx, $cy)
[U]::DblClick($cx, $cy)
Start-Sleep -Milliseconds 900
W ("after dblclick: hung={0}" -f [U]::IsHungAppWindow($H))

# ---- round trip: type -> commit -> alt-tab away -> alt-tab back -> type again ----
$words = @('nihao','zhongguo','shifou','zhao','women','gongzuo','xiexie')
$fail = 0

function TypeWord([string]$w, [IntPtr]$hnd, [int]$procId) {
    $e0 = Get-Process nysrf_server -EA SilentlyContinue
    $ec0 = if ($e0) { $e0.CPU } else { 0 }
    foreach ($ch in $w.ToCharArray()) {
        $vk = [int][char]::ToUpper($ch) - 32
        [U]::Tap([uint16]$vk)
        Start-Sleep -Milliseconds 55
        if ([U]::IsHungAppWindow($hnd)) { return 'HUNG-MID' }
    }
    Start-Sleep -Milliseconds 200
    [U]::Tap([uint16]0x20)
    Start-Sleep -Milliseconds 300
    $e1 = Get-Process nysrf_server -EA SilentlyContinue
    $ec1 = if ($e1) { $e1.CPU } else { 0 }
    $cpuD = $ec1 - $ec0
    if ([U]::IsHungAppWindow($hnd)) { return 'HUNG' }
    $p1 = Get-Process -Id $procId -EA SilentlyContinue
    if (-not $p1) { return 'DIED' }
    if ($cpuD -lt 0.001) { return 'NOENGINE' }   # engine got no request -> keysink lost
    return ('OK engine+{0:N3}s' -f $cpuD)
}

for ($round = 1; $round -le 4; $round++) {
    W ""
    W ("=== round {0} ===" -f $round)
    foreach ($w in $words) {
        $res = TypeWord $w $H $P
        W ("  '{0}' -> {1}" -f $w, $res)
        if ($res -notlike 'OK*') { $fail++; W "  >>> PROBLEM with '$w' ($res)" }
    }
    if ($round -lt 4) {
        W "  alt-tab away..."
        [void][U]::SetForegroundWindow([IntPtr]0)
        [U]::AltTab()
        Start-Sleep -Milliseconds 1200
        W ("  foreground now = 0x{0:X}" -f [U]::GetForegroundWindow())
        W "  alt-tab back..."
        for ($k = 0; $k -lt 3; $k++) {
            [U]::AltTab()
            Start-Sleep -Milliseconds 700
            if ([U]::GetForegroundWindow() -eq $H) { break }
        }
        $fg = [U]::GetForegroundWindow()
        W ("  foreground after coming back = 0x{0:X}  isTarget={1}" -f $fg, ($fg -eq $H))
        if ($fg -ne $H) { [void][U]::SetForegroundWindow($H); Start-Sleep -Milliseconds 600 }
        [U]::DblClick($cx, $cy)
        Start-Sleep -Milliseconds 700
    }
}

W ""
W ("total problems: {0}" -f $fail)
$pEnd = Get-Process -Id $P -EA SilentlyContinue
if ($pEnd) { W ("WPS alive: responding={0} cpu={1:N1}s" -f $pEnd.Responding, $pEnd.CPU) } else { W "WPS DIED" }
$eng = Get-Process nysrf_server -EA SilentlyContinue
if ($eng) { $eng.Refresh(); W ("engine: threads={0} cpu={1:N1}s" -f $eng.Threads.Count, $eng.CPU) }
W "===== done ====="
$script:LINES | Out-File $out -Encoding UTF8
Write-Host ""
Write-Host "result: $out" -ForegroundColor Cyan
