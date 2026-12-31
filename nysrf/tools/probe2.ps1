Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public class Q {
    [DllImport("user32.dll", EntryPoint = "SendInput")]
    public static extern uint SK(uint n, KI[] i, int cb);

    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr h);

    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr h, int c);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);

    [StructLayout(LayoutKind.Sequential)]
    public struct KI {
        public uint type;
        public ushort wVk;
        public ushort wScan;
        public uint dwFlags;
        public uint time;
        public IntPtr extra;
    }

    public static void Tap(ushort vk) {
        KI[] a = new KI[2];
        a[0].type = 1; a[0].wVk = vk;
        a[1].type = 1; a[1].wVk = vk; a[1].dwFlags = 2;
        SK(2, a, Marshal.SizeOf(typeof(KI)));
    }

    public static string Cls() {
        var sb = new StringBuilder(256);
        GetClassNameW(GetForegroundWindow(), sb, 256);
        return sb.ToString();
    }
}
'@

function CheckDll {
    $r = @()
    foreach ($p in (Get-Process -Name et,wps -ErrorAction SilentlyContinue)) {
        $m = $null
        try { $m = $p.Modules | Where-Object { $_.ModuleName -eq 'nysrf.dll' } } catch { }
        if ($m) { $r += ("{0}:LOADED" -f $p.Id) } else { $r += ("{0}:no" -f $p.Id) }
    }
    return ($r -join ' ')
}

$cands = @(Get-Process -Name et,wps -ErrorAction SilentlyContinue |
           Where-Object { $_.MainWindowHandle -ne 0 } |
           Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) { "FATAL: no WPS window"; exit 1 }

$tgt = $cands[0]
$H = $tgt.MainWindowHandle
[void][Q]::ShowWindow($H, 3)
Start-Sleep -Milliseconds 500
[void][Q]::SetForegroundWindow($H)
Start-Sleep -Milliseconds 800

"target pid={0} hwnd=0x{1:X} fg={2}" -f $tgt.Id, $H, [Q]::Cls()
"DLL before typing: " + (CheckDll)

Remove-Item 'C:\ProgramData\nysrf\heartbeat.txt' -Force -ErrorAction SilentlyContinue

foreach ($ch in 'dianzi'.ToCharArray()) {
    [Q]::Tap([uint16]([int][char]::ToUpper($ch) - 32))
    Start-Sleep -Milliseconds 100
}
Start-Sleep -Milliseconds 400

"fg after typing = " + [Q]::Cls()
"DLL after typing: " + (CheckDll)
if (Test-Path 'C:\ProgramData\nysrf\heartbeat.txt') {
    "heartbeat: " + ((Get-Content 'C:\ProgramData\nysrf\heartbeat.txt' -Encoding Unicode) -join ' | ')
} else {
    "heartbeat: NONE"
}

[Q]::Tap([uint16]0x20)
Start-Sleep -Milliseconds 500
if (Test-Path 'C:\ProgramData\nysrf\heartbeat.txt') {
    "after space: " + ((Get-Content 'C:\ProgramData\nysrf\heartbeat.txt' -Encoding Unicode) -join ' | ')
}
"done"
