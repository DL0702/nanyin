# Test the IME inside WPS/et directly: focus the WPS window, type pinyin,
# watch whether nysrf.dll gets loaded into that process and whether it hangs.
# ASCII-only on purpose.
#
# Usage: powershell -ExecutionPolicy Bypass -File G:\nysrf\tools\test-wps.ps1

$ErrorActionPreference = 'Stop'
$out = 'C:\ProgramData\nysrf\wps-test.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'
$script:LINES = @()
function W([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    $script:LINES += $line
}

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class U {
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint c);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] i, int cb);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, int c);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
    public delegate bool EnumProc(IntPtr h, IntPtr p);

    [StructLayout(LayoutKind.Sequential)]
    public struct INPUT { public uint type; public KEYBDINPUT ki; public long pad; }
    [StructLayout(LayoutKind.Sequential)]
    public struct KEYBDINPUT {
        public ushort wVk; public ushort wScan; public uint dwFlags;
        public uint time; public IntPtr dwExtraInfo;
    }
    public static void Tap(ushort vk) {
        INPUT[] a = new INPUT[2];
        a[0].type = 1; a[0].ki.wVk = vk;
        a[1].type = 1; a[1].ki.wVk = vk; a[1].ki.dwFlags = 2;
        SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
    }
    public static string Text(IntPtr h) {
        var sb = new StringBuilder(512);
        GetWindowTextW(h, sb, 512);
        return sb.ToString();
    }
    public static string Cls(IntPtr h) {
        var sb = new StringBuilder(256);
        GetClassNameW(h, sb, 256);
        return sb.ToString();
    }
}
'@

# ---- 1. enumerate top-level windows, find WPS ones ----
$wins = @()
$cb = [U+EnumProc]{
    param($h, $p)
    if ([U]::IsWindowVisible($h)) {
        $cls = [U]::Cls($h)
        $txt = [U]::Text($h)
        $pid2 = 0
        [U]::GetWindowThreadProcessId($h, [ref]$pid2) | Out-Null
        $proc = Get-Process -Id $pid2 -ErrorAction SilentlyContinue
        if ($proc -and ($proc.Name -in @('wps','et','Rwork3.0','notepad'))) {
            $script:wins += [pscustomobject]@{
                Hwnd = $h; Pid = $pid2; Proc = $proc.Name; Cls = $cls; Title = $txt
            }
        }
    }
    return $true
}
[U]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null

W "found $($script:wins.Count) WPS/et/Rwork/notepad top-level windows:"
foreach ($w in $script:wins) {
    W ("  {0} pid={1,-6} cls={2,-28} title='{3}'" -f $w.Proc, $w.Pid, $w.Cls, $w.Title)
}
if ($script:wins.Count -eq 0) { W "FATAL: no WPS window found - open a spreadsheet first"; $script:LINES | Out-File $out -Encoding UTF8; exit 1 }

$target = $script:wins | Where-Object { $_.Proc -in @('wps','et') } | Select-Object -First 1
if (-not $target) { $target = $script:wins[0] }
W ("target window: {0} pid={1} hwnd={2} title='{3}'" -f $target.Proc, $target.Pid, $target.Hwnd, $target.Title)

# ---- 2. is nysrf.dll already loaded in that pid? ----
function DllLoaded([int]$thePid) {
    $p = Get-Process -Id $thePid -ErrorAction SilentlyContinue
    if (-not $p) { return 'PROCESS-GONE' }
    $m = $p.Modules | Where-Object { $_.ModuleName -eq 'nysrf.dll' }
    if ($m) { return 'YES' } else { return 'no' }
}
W ("before typing: nysrf.dll in pid {0} = {1}" -f $target.Pid, (DllLoaded $target.Pid))

# ---- 3. focus + type ----
[U]::SetForegroundWindow($target.Hwnd) | Out-Null
Start-Sleep -Milliseconds 800

$cases = @('s','shi','nihao','zhongguo','shifou','zhao','ku')
foreach ($c in $cases) {
    $proc0 = Get-Process -Id $target.Pid -ErrorAction SilentlyContinue
    $cpu0 = if ($proc0) { $proc0.CPU } else { 0 }
    $t0 = Get-Date

    foreach ($ch in $c.ToCharArray()) {
        $vk = [int][char]::ToUpper($ch) - 32
        [U]::Tap([uint16]$vk)
        Start-Sleep -Milliseconds 45
    }
    Start-Sleep -Milliseconds 150
    [U]::Tap([uint16]0x20)   # space commits
    Start-Sleep -Milliseconds 200

    $dt = ((Get-Date) - $t0).TotalSeconds
    $proc1 = Get-Process -Id $target.Pid -ErrorAction SilentlyContinue
    $hung = [U]::IsHungAppWindow($target.Hwnd)
    $dll = DllLoaded $target.Pid
    $fgIsTarget = ([U]::GetForegroundWindow() -eq $target.Hwnd)

    if ($proc1) {
        $cpuD = $proc1.CPU - $cpu0
        W ("typed '{0}' in {1:N2}s  wps.cpu+={2:N2}s  hung={3}  dll={4}  stillForeground={5}" -f
           $c, $dt, $cpuD, $hung, $dll, $fgIsTarget)
    } else {
        W ("typed '{0}': WPS PROCESS DIED" -f $c)
        break
    }
    if ($hung -or -not $fgIsTarget) {
        W "  >>> host unresponsive or focus lost - stopping"
        break
    }
}

# ---- 4. engine state ----
$eng = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($eng) {
    $eng.Refresh()
    W ("engine threads={0} handles={1} mem={2}MB cpu={3}s" -f $eng.Threads.Count, $eng.HandleCount, [math]::Round($eng.WorkingSet64/1MB,1), [math]::Round($eng.CPU,2))
}

W "===== done ====="
$script:LINES | Out-File $out -Encoding UTF8
Write-Host ""
Write-Host "result: $out" -ForegroundColor Cyan
