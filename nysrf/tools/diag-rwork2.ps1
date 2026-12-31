$ErrorActionPreference = 'Continue'

Write-Output "=== 1. Rwork3.0 各进程的位数 / 是否加载 nysrf ==="
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class BT {
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool IsWow64Process(IntPtr h, out bool wow);
    [DllImport("kernel32.dll")]
    public static extern bool CloseHandle(IntPtr h);
    public static string Bits(uint pid) {
        IntPtr h = OpenProcess(0x1000, false, pid);
        if (h == IntPtr.Zero) return "?";
        bool wow = false;
        bool ok = IsWow64Process(h, out wow);
        CloseHandle(h);
        if (!ok) return "?";
        return wow ? "32-bit" : "64-bit";
    }
}
'@ -ErrorAction SilentlyContinue

foreach ($p in (Get-Process -Name 'Rwork3.0' -ErrorAction SilentlyContinue)) {
    $bits = [BT]::Bits([uint32]$p.Id)
    $dll = 'no'
    try {
        $m = $p.Modules | Where-Object { $_.ModuleName -like 'nysrf*' }
        if ($m) { $dll = (Split-Path $m[0].FileName -Leaf) }
    } catch { $dll = 'unreadable' }
    $hasMain = $p.MainWindowHandle -ne 0
    Write-Output ("  pid=" + $p.Id + " " + $bits + " mainWin=" + $hasMain + " dll=" + $dll + " threads=" + $p.Threads.Count)
}

Write-Output ""
Write-Output "=== 2. 找 Rwork 的安装目录与可执行文件 ==="
foreach ($p in (Get-Process -Name 'Rwork3.0' -ErrorAction SilentlyContinue | Select-Object -First 1)) {
    try {
        $wmi = Get-CimInstance Win32_Process -Filter ("ProcessId=" + $p.Id) -ErrorAction SilentlyContinue
        Write-Output ("  exe: " + $wmi.ExecutablePath)
        Write-Output ("  cmd: " + $wmi.CommandLine)
    } catch { }
}

Write-Output ""
Write-Output "=== 3. TSF 当前激活的 profile（本会话线程）==="
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class TSFP {
    [DllImport("msctf.dll")]
    public static extern int TF_GetThreadMgr(out IntPtr ppTm);
}
'@ -ErrorAction SilentlyContinue

Write-Output ""
Write-Output "=== 4. 润工作是不是走 IMM32 而不是 TSF ==="
Write-Output "  （检查它的进程里有没有加载 msctf.dll）"
foreach ($p in (Get-Process -Name 'Rwork3.0' -ErrorAction SilentlyContinue)) {
    try {
        $m = $p.Modules | Where-Object { $_.ModuleName -in @('msctf.dll', 'msctfime.dll', 'msimtf.dll') }
        $names = ($m | ForEach-Object { $_.ModuleName }) -join ', '
        Write-Output ("  pid=" + $p.Id + " TSF modules: " + $(if ($names) { $names } else { 'NONE' }))
    } catch {
        Write-Output ("  pid=" + $p.Id + " modules unreadable")
    }
}
