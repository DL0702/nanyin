Add-Type -Namespace E -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
'@
[E.U]::EnumWindows({ param($h, $l)
  $sb = New-Object System.Text.StringBuilder 256
  [E.U]::GetClassNameW($h, $sb, 256) | Out-Null
  $cn = $sb.ToString()
  if ($cn -like '*nysrf*') { Write-Host ("hwnd={0} class={1}" -f $h, $cn) }
  return $true
}, [IntPtr]::Zero) | Out-Null
Write-Host 'enum done'
