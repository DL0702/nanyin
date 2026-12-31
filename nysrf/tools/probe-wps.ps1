Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text;
public class Q {
  [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SK(uint n, KI[] i, int cb);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [StructLayout(LayoutKind.Sequential)] public struct KI { public uint type; public ushort wVk, wScan; public uint dwFlags, time; public IntPtr extra; }
  public static void Tap(ushort vk){ KI[] a=new KI[2]; a[0].type=1; a[0].wVk=vk; a[1].type=1; a[1].wVk=vk; a[1].dwFlags=2; SK(2,a,Marshal.SizeOf(typeof(KI))); }
  public static string Cls(IntPtr h){ if(h==IntPtr.Zero) return "(null)"; var sb=new StringBuilder(256); GetClassNameW(h,sb,256); return sb.ToString(); }
}
'@
$log = @()
function W($m) { Write-Host $m; $script:log += $m }

function CheckDll {
    $r = @()
    foreach ($p in (Get-Process -Name et,wps -ErrorAction SilentlyContinue)) {
        $m = $null
        try { $m = $p.Modules | Where-Object { $_.ModuleName -eq 'nysrf.dll' } } catch {}
        $r += ("{0}:{1}" -f $p.Id, $(if ($m) { "LOADED" } else { "no" }))
    }
    return ($r -join ' ')
}

$cands = @(Get-Process -Name et,wps -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Sort-Object StartTime -Descending)
if ($cands.Count -eq 0) { W "FATAL: no WPS"; exit 1 }
$tgt = $cands[0]
$H = $tgt.MainWindowHandle
[void][Q]::ShowWindow($H, 3); Start-Sleep -Milliseconds 500
[void][Q]::SetForegroundWindow($H); Start-Sleep -Milliseconds 800
W ("target pid={0} hwnd=0x{1:X} cls={2}" -f $tgt.Id, $H, [Q]::Cls($H))
W ("DLL 加载情况(打字前): " + (CheckDll))

# 双击一个单元格进入编辑态
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public class M {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll", EntryPoint="SendInput")] public static extern uint SM(uint n, MI[] i, int cb);
  [StructLayout(LayoutKind.Sequential)] public struct MI { public uint type; public int dx, dy; public uint md, dwFlags, time; public IntPtr extra; }
  public static void Dbl(int x, int y) {
    SetCursorPos(x, y); System.Threading.Thread.Sleep(200);
    for (int i = 0; i < 2; i++) {
      MI[] a = new MI[1]; a[0].type = 0; a[0].dwFlags = 2; SM(1, a, Marshal.SizeOf(typeof(MI)));
      System.Threading.Thread.Sleep(40);
      a[0].dwFlags = 4; SM(1, a, Marshal.SizeOf(typeof(MI)));
      System.Threading.Thread.Sleep(50);
    }
  }
}
'@
[M]::Dbl(123, 444)
Start-Sleep -Milliseconds 900
W ("双击后 cls={0}  DLL: {1}" -f [Q]::Cls([Q]::GetForegroundWindow()), (CheckDll))

Remove-Item 'C:\ProgramData\nysrf\heartbeat.txt' -Force -ErrorAction SilentlyContinue

# 打字
foreach ($ch in 'dianzi'.ToCharArray()) { [Q]::Tap([uint16]([int][char]::ToUpper($ch) - 32)); Start-Sleep -Milliseconds 100 }
Start-Sleep -Milliseconds 500
W ("打字后 DLL: " + (CheckDll))
if (Test-Path 'C:\ProgramData\nysrf\heartbeat.txt') {
    W ("心跳: " + ((Get-Content 'C:\ProgramData\nysrf\heartbeat.txt' -Encoding Unicode) -join ' | '))
} else { W "心跳: 无" }
[Q]::Tap([uint16]0x20)
Start-Sleep -Milliseconds 500
if (Test-Path 'C:\ProgramData\nysrf\heartbeat.txt') {
    W ("提交后心跳: " + ((Get-Content 'C:\ProgramData\nysrf\heartbeat.txt' -Encoding Unicode) -join ' | '))
}
W "done"
$log | Out-File 'C:\ProgramData\nysrf\wps-probe.txt' -Encoding UTF8
