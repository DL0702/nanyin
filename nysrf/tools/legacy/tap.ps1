# tap.ps1: one Win+Space tap (cycles input method)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class TAPK {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
}
"@
[TAPK]::keybd_event(0x5B, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
[TAPK]::keybd_event(0x20, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[TAPK]::keybd_event(0x20, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 250
[TAPK]::keybd_event(0x5B, 0, 2, [UIntPtr]::Zero)
