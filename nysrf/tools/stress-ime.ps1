# IME stress test using a WinForms TextBox as a real TSF host.
# ASCII-only on purpose (non-ASCII in .ps1 read as ANSI breaks the parser).
#
# Usage: powershell -STA -ExecutionPolicy Bypass -File G:\nysrf\tools\stress-ime.ps1
#
# What it does:
#   1. Snapshot engine state.
#   2. Create a WinForms window with a multiline TextBox and focus it.
#      (A WinForms TextBox is a real native EDIT control and is a full TSF host,
#       so nysrf's TIP gets activated exactly like in Notepad/WPS.)
#   3. SendInput a list of pinyin groups into it, each followed by Space.
#   4. Sample engine CPU the whole time; detect UI hangs.
#   5. Compare typed pinyin against what the TextBox received.
#   6. Write everything to C:\ProgramData\nysrf\stress.txt

$ErrorActionPreference = 'Stop'
$out = 'C:\ProgramData\nysrf\stress.txt'
$null = New-Item -ItemType Directory -Force -Path 'C:\ProgramData\nysrf'
$script:LINES = @()

function W([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    $script:LINES += $line
}

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class N {
    [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] i, int cb);
    [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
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
}
'@

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

# ---- 1. engine baseline ----
$eng = Get-Process nysrf_server -ErrorAction SilentlyContinue
if (-not $eng) { W "FATAL: engine not running"; $script:LINES | Out-File $out -Encoding UTF8; exit 1 }
$eng.Refresh()
$cpu0 = $eng.CPU
W ("engine pid={0} threads={1} mem={2}MB cpu={3}s" -f $eng.Id, $eng.Threads.Count, [math]::Round($eng.WorkingSet64/1MB,1), [math]::Round($cpu0,2))

# ---- 2. WinForms TSF host ----
$form = New-Object System.Windows.Forms.Form
$form.Text = 'nysrf stress host'
$form.Width = 900
$form.Height = 420
$form.StartPosition = 'Manual'
$form.Left = 100
$form.Top = 100
$tb = New-Object System.Windows.Forms.TextBox
$tb.Multiline = $true
$tb.Dock = 'Fill'
$tb.Font = New-Object System.Drawing.Font('Microsoft YaHei', 14)
$form.Controls.Add($tb)
$form.Add_Shown({ $form.Activate(); $tb.Focus() })
$form.Show()
[System.Windows.Forms.Application]::DoEvents()
Start-Sleep -Milliseconds 500
[System.Windows.Forms.Application]::DoEvents()
W ("form hwnd={0}  edit hwnd={1}" -f $form.Handle, $tb.Handle)

# make sure the input language actually flips to nysrf (TSF does it on focus)
Start-Sleep -Milliseconds 400
[System.Windows.Forms.Application]::DoEvents()

# ---- 3. type ----
$cases = @('nihao','zhongguo','shifou','woshi','zhao','ku','de','beijing','txsp','aqy',
           'jintiantianqi','women','meiyou','zhidan','yule','sang','nan','dianzi','baocun','tongzhi')
$cpuSamples = @()
$hung = 0
$t0 = Get-Date
$lastCpu = (Get-Process nysrf_server -ErrorAction SilentlyContinue).CPU
$lastT = [Environment]::TickCount

foreach ($c in $cases) {
    foreach ($ch in $c.ToCharArray()) {
        $vk = [int][char]::ToUpper($ch) - 32
        [N]::Tap([uint16]$vk)
        Start-Sleep -Milliseconds 22
        [System.Windows.Forms.Application]::DoEvents()
    }
    Start-Sleep -Milliseconds 120
    [N]::Tap([uint16]0x20)     # space commits
    Start-Sleep -Milliseconds 90
    [System.Windows.Forms.Application]::DoEvents()

    $p = Get-Process nysrf_server -ErrorAction SilentlyContinue
    if ($p) {
        $p.Refresh()
        $now = $p.CPU
        $t = [Environment]::TickCount
        $dt = ($t - $lastT) / 1000.0
        if ($dt -gt 0) { $cpuSamples += [math]::Round((($now - $lastCpu) / $dt) * 100, 1) }
        $lastCpu = $now; $lastT = $t
    } else {
        W "engine disappeared mid-test!"
    }
    if ([N]::IsHungAppWindow($form.Handle)) { $hung++; W "host window NOT RESPONDING (hit $hung)" }
}

$elapsed = ((Get-Date) - $t0).TotalSeconds
W ("typed {0} groups in {1:N2}s ({2:N1} ms/group)" -f $cases.Count, $elapsed, ($elapsed*1000/$cases.Count))
W ("host hung count = {0}" -f $hung)

# ---- 4. read back ----
[System.Windows.Forms.Application]::DoEvents()
Start-Sleep -Milliseconds 400
$txt = $tb.Text
$flat = ($txt -replace "`r", '') -replace "`n", ''
W ("readback length={0}" -f $flat.Length)
W ("readback text: {0}" -f $flat)
$hex = ''
foreach ($ch in $flat.ToCharArray() | Select-Object -First 120) { $hex += ('{0:X4} ' -f [int][char]$ch) }
W ("readback hex: {0}" -f $hex)

$cjk = 0; $ascii = 0
foreach ($ch in $flat.ToCharArray()) {
    if ([int][char]$ch -ge 0x4E00 -and [int][char]$ch -le 0x9FFF) { $cjk++ }
    elseif ([int][char]$ch -lt 128) { $ascii++ }
}
W ("chars: CJK={0} ascii={1}" -f $cjk, $ascii)

# ---- 5. engine after ----
$eng2 = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($eng2) {
    $eng2.Refresh()
    W ("engine after: threads={0} mem={1}MB cpu_delta={2}s" -f $eng2.Threads.Count, [math]::Round($eng2.WorkingSet64/1MB,1), [math]::Round($eng2.CPU-$cpu0,2))
} else {
    W "FATAL: engine crashed during test"
}
if ($cpuSamples.Count -gt 0) {
    $maxPct = ($cpuSamples | Measure-Object -Maximum).Maximum
    $avgPct = [math]::Round(($cpuSamples | Measure-Object -Average).Average, 1)
    W ("engine cpu while typing: avg={0}% max={1}%" -f $avgPct, $maxPct)
    if ($maxPct -gt 150) { W "WARNING: engine peaked above 1.5 cores (busy loop?)" }
    else { W "OK: engine cpu reasonable" }
}

# ---- 6. cleanup ----
$form.Close()
W "===== done ====="
$script:LINES | Out-File $out -Encoding UTF8
Write-Host ""
Write-Host "result: $out" -ForegroundColor Cyan
