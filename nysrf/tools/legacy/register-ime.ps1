# register-ime.ps1: elevate for admin part, then activate the layout for this session.
Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', 'G:\nysrf\tools\register-ime-admin.ps1' | Out-Null
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class KBL {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)]
  public static extern IntPtr LoadKeyboardLayout(string klid, uint flags);
}
"@
[KBL]::LoadKeyboardLayout('E0200804', 1) | Out-Null  # KLF_ACTIVATE
Write-Host 'ime layout loaded'
