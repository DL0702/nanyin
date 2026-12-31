$ErrorActionPreference = 'Continue'

Write-Output "=== 1. 引擎 / 管道 ==="
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if ($e) {
    Write-Output ("  engine RUNNING pid=" + $e.Id + " start=" + $e.StartTime.ToString('MM-dd HH:mm'))
} else {
    Write-Output "  engine NOT RUNNING"
}
Write-Output ("  pipe exists: " + (Test-Path '\\.\pipe\nysrf-ipc'))

Write-Output ""
Write-Output "=== 2. WPS 进程加载的 DLL ==="
foreach ($q in (Get-Process -Name et,wps -ErrorAction SilentlyContinue)) {
    $mod = $null
    try { $mod = $q.Modules | Where-Object { $_.ModuleName -like 'nysrf*' } } catch { }
    if ($mod) {
        Write-Output ("  " + $q.Name + " pid=" + $q.Id + " start=" + $q.StartTime.ToString('MM-dd HH:mm') + " dll=" + (Split-Path $mod[0].FileName -Leaf))
    } else {
        Write-Output ("  " + $q.Name + " pid=" + $q.Id + " start=" + $q.StartTime.ToString('MM-dd HH:mm') + " dll=NOT LOADED")
    }
}

Write-Output ""
Write-Output "=== 3. 注册表 InprocServer32 ==="
$key = 'HKLM:\Software\Classes\CLSID\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}\InprocServer32'
$reg = (Get-ItemProperty $key -Name '(default)' -ErrorAction SilentlyContinue).'(default)'
Write-Output ("  " + $reg)

Write-Output ""
Write-Output "=== 4. heartbeat tail ==="
$hb = 'C:\ProgramData\nysrf\heartbeat.txt'
if (Test-Path $hb) {
    Get-Content $hb -Encoding Unicode -ErrorAction SilentlyContinue | Select-Object -Last 5 | ForEach-Object { Write-Output ("  " + $_) }
    Write-Output ("  last write: " + (Get-Item $hb).LastWriteTime)
} else {
    Write-Output "  no heartbeat file"
}

Write-Output ""
Write-Output "=== 5. installed nysrf DLLs ==="
Get-ChildItem 'C:\Windows\System32' -Filter 'nysrf*' -ErrorAction SilentlyContinue | ForEach-Object {
    $sig = (Get-AuthenticodeSignature $_.FullName -ErrorAction SilentlyContinue).Status
    Write-Output ("  " + $_.Name + "  " + $_.LastWriteTime.ToString('MM-dd HH:mm') + "  sig=" + $sig)
}

Write-Output ""
Write-Output "=== 6. build output ==="
$b = 'G:\nysrf\build\Release\nysrf.dll'
if (Test-Path $b) {
    Write-Output ("  build nysrf.dll " + (Get-Item $b).LastWriteTime.ToString('MM-dd HH:mm') + " sig=" + (Get-AuthenticodeSignature $b -ErrorAction SilentlyContinue).Status)
}
