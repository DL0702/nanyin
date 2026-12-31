param([string]$Version = '')

# 生成单文件安装包：setup_stub.exe + payload.zip + 24 字节尾部
# （不用 IExpress：其 WEXTRACT 在本机会报 "不支持此系统的簇大小"，CAB 本身完好）
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
# 版本自动递增：未指定 -Version 时读 tools\version.txt，patch +1 并写回
$verFile = Join-Path $root 'tools\version.txt'
if (-not $Version) {
  $cur = '1.0.0'
  if (Test-Path $verFile) { $cur = (Get-Content $verFile -TotalCount 1).Trim() }
  $parts = $cur.Split('.')
  while ($parts.Count -lt 3) { $parts += '0' }
  $Version = $parts[0] + '.' + $parts[1] + '.' + ([int]$parts[2] + 1)
  Write-Host ('版本自动递增：' + $cur + ' -> ' + $Version)
}
Set-Content $verFile $Version -Encoding ASCII -NoNewline

$dist = Join-Path $root 'dist'
$zip = Join-Path $dist ('nysrf-' + $Version + '.zip')
$stub = Join-Path $root 'build\Release\setup_stub.exe'
$out = Join-Path $dist ('nysrf-' + $Version + '-setup.exe')

# 先给服务端签名：UIAccess 需要可信签名，未签名时 shell/AppInfo 无法启动它
# （实测：重链接后忘签名 -> 安装器 [5/5] 启动引擎失败、watchdog 报 err=8235）
$signtool = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe'
$pfx = Join-Path $root '.tmp\nysrf-dev.pfx'
$srvExe = Join-Path $root 'build\Release\nysrf_server.exe'
if ((Test-Path $signtool) -and (Test-Path $pfx)) {
  & $signtool sign /fd SHA256 /f $pfx /p nysrf /d nysrf $srvExe | Out-Null
  $sig = (Get-AuthenticodeSignature $srvExe).Status
  if ($sig -ne 'Valid') { throw ('server 签名失败：' + $sig) }
  Write-Host ('0) server 已签名：' + $sig)
} else {
  Write-Warning '没有 signtool/pfx，server 未签名：UIAccess 启动会失败'
}

# 生成 uninstall.exe：同一个 stub + 卸载脚本 zip + 尾部 NYSRFUP1
$unzipDir = Join-Path $env:TEMP ('nysrf-uninst-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $unzipDir -Force | Out-Null
Copy-Item (Join-Path $root 'install\uninstall-ui.ps1') $unzipDir -Force
Copy-Item (Join-Path $root 'install\uninstall.ps1') $unzipDir -Force
$uiExe = Join-Path $root 'build\Release\installer_ui.exe'
if (Test-Path $uiExe) { Copy-Item $uiExe $unzipDir -Force } else { Write-Warning 'installer_ui.exe missing' }
$logo = Join-Path $root 'assets\icons\nysrf-256.png'
if (Test-Path $logo) { Copy-Item $logo $unzipDir -Force }
$uzip = Join-Path $env:TEMP ('nysrf-uninst-' + [guid]::NewGuid().ToString('N') + '.zip')
Compress-Archive -Path (Join-Path $unzipDir '*') -DestinationPath $uzip -Force
$usb = [System.IO.File]::ReadAllBytes($stub)
$uzb = [System.IO.File]::ReadAllBytes($uzip)
$ums = New-Object System.IO.MemoryStream
$ums.Write($usb, 0, $usb.Length)
$ums.Write($uzb, 0, $uzb.Length)
$utr = New-Object byte[] 24
[System.Text.Encoding]::ASCII.GetBytes('NYSRFUP1').CopyTo($utr, 0)
[System.BitConverter]::GetBytes([uint64]$usb.Length).CopyTo($utr, 8)
[System.BitConverter]::GetBytes([uint64]$uzb.Length).CopyTo($utr, 16)
$ums.Write($utr, 0, 24)
$uninstExe = Join-Path $root 'build\Release\uninstall.exe'
[System.IO.File]::WriteAllBytes($uninstExe, $ums.ToArray())
$ums.Dispose()
Remove-Item $unzipDir -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item $uzip -Force -ErrorAction SilentlyContinue
Write-Host ('0.5) uninstall.exe 已生成：' + $uninstExe)
if ((Test-Path $signtool) -and (Test-Path $pfx)) {
  & $signtool sign /fd SHA256 /f $pfx /p nysrf /d nysrf $uninstExe | Out-Null
  Write-Host ('    uninstall.exe 签名：' + (Get-AuthenticodeSignature $uninstExe).Status)
}

Write-Host '1) 生成绿色包 zip...'
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\package.ps1') -Version $Version -KeepFolder | Out-Null
if (-not (Test-Path $zip)) { throw ('missing ' + $zip) }
if (-not (Test-Path $stub)) { throw ('missing ' + $stub + ' (run build.bat first)') }

# ---- 2) 用 NSIS 生成向导式安装包（界面同 Notepad DL 安装器）----
# 升级/卸载选择页 -> 选定安装位置 -> 正在安装 -> 完成（可勾选运行）。
# 实际安装逻辑仍由包里的 install.ps1 完成。
$stage = Join-Path $dist ('nysrf-' + $Version)
if (-not (Test-Path (Join-Path $stage 'install.ps1'))) { throw ('missing stage ' + $stage) }
$nsisExe = $null
$cache = Join-Path $env:LOCALAPPDATA 'electron-builder\Cache'
if (Test-Path $cache) {
  $nsisExe = Get-ChildItem $cache -Recurse -Filter 'makensis.exe' -ErrorAction SilentlyContinue |
             Where-Object { $_.DirectoryName -match 'nsis-3' } | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $nsisExe) { throw 'makensis.exe not found (NSIS not in electron-builder cache)' }
Write-Host ('2) NSIS 生成向导安装包: ' + $nsisExe)
& $nsisExe /V2 ('/DSTAGE=' + $stage) ('/DOUTFILE=' + $out) ('/DROOT=' + $root) (Join-Path $root 'tools\nysrf-installer.nsi')
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $out)) { throw ('NSIS compile failed: ' + $LASTEXITCODE) }

$len = (Get-Item $out).Length
Write-Host ''
if ((Test-Path $signtool) -and (Test-Path $pfx)) {
  & $signtool sign /fd SHA256 /f $pfx /p nysrf /d nysrf $out | Out-Null
  $ss = (Get-AuthenticodeSignature $out).Status
  Write-Host ('    setup.exe 签名：' + $ss)
  if ($ss -ne 'Valid') { Write-Warning 'setup.exe 签名无效' }
}
Write-Host ('EXE: ' + $out + '  (' + [math]::Round($len / 1MB, 2) + ' MB)')


if ($len -lt 2MB) { throw '安装包太小，载荷没拼进去' }
