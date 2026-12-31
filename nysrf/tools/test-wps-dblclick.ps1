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
}
'@

$out = 'C:\ProgramData\nysrf\wps-dblclick.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'
$script:LINES = @()
function W([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    $script:LINES += $line
}

# ---- find WPS window ----
$cands = @(Get-Process -Name et,wps -ErrorAction SilentlyContinue |
           Where-Object { $_.MainWindowHandle -ne 0 } |
           Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) {
    W "FATAL: no WPS window"
    $script:LINES | Out-File $out -Encoding UTF8
    exit 1
}
W "candidate WPS windows:"
foreach ($c in $cands) {
    W ("  {0} pid={1} hwnd=0x{2:X} title=[{3}]" -f $c.Name, $c.Id, $c.MainWindowHandle, $c.MainWindowTitle)
}
$H = $cands[0].MainWindowHandle
$P = $cands[0].Id
W ("target: pid={0} hwnd=0x{1:X}" -f $P, $H)

# ---- maximize + focus ----
[void][U]::ShowWindow($H, 3)
Start-Sleep -Milliseconds 700
[void][U]::SetForegroundWindow($H)
Start-Sleep -Milliseconds 900

$r = New-Object U+RECT
[void][U]::GetWindowRect($H, [ref]$r)
W ("rect L={0} T={1} R={2} B={3}" -f $r.L, $r.T, $r.R, $r.B)

# grid area
$cx = [int]($r.L + ($r.R - $r.L) * 0.45)
$cy = [int]($r.T + ($r.B - $r.T) * 0.62)
W ("double-click at ({0},{1})" -f $cx, $cy)
[U]::DblClick($cx, $cy)
Start-Sleep -Milliseconds 900

$h0 = [U]::IsHungAppWindow($H)
W ("after dblclick: hung={0} foreground={1}" -f $h0, ([U]::GetForegroundWindow() -eq $H))
if ($h0) {
    W "FATAL: hung right after double-click"
    $script:LINES | Out-File $out -Encoding UTF8
    exit 1
}

# ---- type ----
$cases = @('s','shi','zhongguo','nihao','shifou','zhao','ku','de','beijing','women')
$t_start = Get-Date
$bad = 0
foreach ($c in $cases) {
    $p0 = Get-Process -Id $P -ErrorAction SilentlyContinue
    if (-not $p0) { W "WPS died before '$c'"; break }
    $cpu0 = $p0.CPU
    $t0 = Get-Date

    foreach ($ch in $c.ToCharArray()) {
        $vk = [int][char]::ToUpper($ch) - 32
        [U]::Tap([uint16]$vk)
        Start-Sleep -Milliseconds 60
        if ([U]::IsHungAppWindow($H)) {
            W ("  HUNG while typing letter '{0}' of '{1}'" -f $ch, $c)
            $bad++
            break
        }
    }
    if ($bad -gt 0) { break }

    Start-Sleep -Milliseconds 200
    [U]::Tap([uint16]0x20)      # space commits
    Start-Sleep -Milliseconds 280

    $dt = ((Get-Date) - $t0).TotalSeconds
    $p1 = Get-Process -Id $P -ErrorAction SilentlyContinue
    $hung = [U]::IsHungAppWindow($H)
    if ($p1) {
        W ("  '{0}' -> {1:N2}s  wps.cpu+={2:N2}s  hung={3}" -f $c, $dt, ($p1.CPU - $cpu0), $hung)
    } else {
        W ("  '{0}' -> WPS PROCESS DIED" -f $c)
        $bad++
        break
    }
    if ($hung) {
        W "  HUNG after committing '$c'"
        $bad++
        break
    }
}

W ("total typing: {0:N2}s, problems: {1}" -f ((Get-Date) - $t_start).TotalSeconds, $bad)

$pEnd = Get-Process -Id $P -ErrorAction SilentlyContinue
if ($pEnd) {
    W ("WPS alive: cpu={0:N1}s threads={1} mem={2}MB responding={3}" -f $pEnd.CPU, $pEnd.Threads.Count, [math]::Round($pEnd.WorkingSet64/1MB,1), $pEnd.Responding)
} else {
    W "WPS DIED"
}
$eng = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($eng) {
    $eng.Refresh()
    W ("engine: threads={0} handles={1} mem={2}MB cpu={3}s" -f $eng.Threads.Count, $eng.HandleCount, [math]::Round($eng.WorkingSet64/1MB,1), [math]::Round($eng.CPU,2))
}
W "===== done ====="
$script:LINES | Out-File $out -Encoding UTF8
Write-Host ""
Write-Host "result: $out" -ForegroundColor Cyan
