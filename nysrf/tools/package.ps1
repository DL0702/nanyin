#Requires -Version 5.1
<#
  nysrf 拼音输入法 - 打包脚本（生成可分发的 ZIP）

  产物结构（解压后直接跑 install.ps1）：
      nysrf-<版本>\
        install.ps1           安装（会自提权）
        uninstall.ps1         卸载
        README.txt            说明
        payload\
          nysrf64.dll         64 位 TSF 输入法 DLL
          # IMM32 通道（给 UWP/CoreText 宿主用：开始菜单搜索、设置等）
          nysrf32.dll         32 位 TSF 输入法 DLL
          nysrf_server.exe    引擎（静态链接 CRT）
          dict.bin charfreq.txt enwords.txt t2s.txt t2s_phrases.txt extra.txt
          themes\*.theme      皮肤

  用法：先在仓库根目录 build.bat 构建，然后
        powershell -ExecutionPolicy Bypass -File tools\package.ps1
  保持纯 ASCII。
#>
param(
  [string]$Version = '1.0.1',
  [switch]$KeepFolder
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$rel = Join-Path $root 'build\Release'
$rel32 = Join-Path $root 'build32\Release'
$inst = Join-Path $root 'install'
$distRoot = Join-Path $root 'dist'
$stage = Join-Path $distRoot ('nysrf-' + $Version)
$payload = Join-Path $stage 'payload'

# ---------- 校验构建产物 ----------
$need = @(
  (Join-Path $rel  'nysrf.dll'),
  (Join-Path $rel  'nysrf_server.exe'),
  (Join-Path $rel  'dict.bin'),
  (Join-Path $rel  'themes')
)
foreach ($p in $need) {
  if (-not (Test-Path $p)) { throw ('缺少构建产物：' + $p + '  （先在仓库根目录运行 build.bat）') }
}
$have32 = Test-Path (Join-Path $rel32 'nysrf.dll')
if (-not $have32) { Write-Warning 'build32\Release\nysrf.dll 不在，包里将没有 32 位支持' }

# ---------- 组装 ----------
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $payload -Force | Out-Null
Set-Content (Join-Path $stage 'version.txt') $Version -Encoding ASCII -NoNewline

Copy-Item (Join-Path $rel 'nysrf.dll')        (Join-Path $payload 'nysrf64.dll') -Force
if ($have32) { Copy-Item (Join-Path $rel32 'nysrf.dll') (Join-Path $payload 'nysrf32.dll') -Force }
Copy-Item (Join-Path $rel 'nysrf_server.exe') $payload -Force
Set-Content (Join-Path $payload 'version.txt') $Version -Encoding ASCII -NoNewline
$dataRoot = Join-Path $root 'data'
$uninst = Join-Path $rel 'uninstall.exe'
if (Test-Path $uninst) { Copy-Item $uninst $payload -Force } else { Write-Warning 'uninstall.exe missing' }
foreach ($n in @('dict.bin', 'bigram.bin', 'charfreq.txt', 'enwords.txt', 't2s.txt', 't2s_phrases.txt', 'extra.txt', 's2t.txt', 's2t_phrases.txt', 'readingrank.txt', 'chaizi.txt', 'badpinyin.txt')) {
  $p = Join-Path $dataRoot $n
  if (-not (Test-Path $p)) { $p = Join-Path $rel $n }  # data\ 优先，build\Release 里可能是旧副本
  if (Test-Path $p) { Copy-Item $p $payload -Force } else { Write-Warning ('数据文件缺失：' + $n) }
}
Copy-Item (Join-Path $rel 'themes') $payload -Recurse -Force
# 常驻守护进程（登录启动、5 秒巡检拉起 server）
$wd = Join-Path $rel 'watchdog.exe'
if (Test-Path $wd) { Copy-Item $wd (Join-Path $payload 'nysrf_watchdog.exe') -Force } else { Write-Warning 'watchdog.exe missing' }
# 自签名证书（让目标机信任 server 的 UIAccess 签名）
$cer = Join-Path $root 'assets\certs\nysrf-dev.cer'
if (Test-Path $cer) { Copy-Item $cer $payload -Force } else { Write-Warning 'nysrf-dev.cer missing' }

Copy-Item (Join-Path $inst 'install.ps1')   $stage -Force
$uiExe = Join-Path $rel 'installer_ui.exe'
if (Test-Path $uiExe) { Copy-Item $uiExe $stage -Force } else { Write-Warning 'installer_ui.exe missing' }
Copy-Item (Join-Path $inst 'install-ui.ps1') $stage -Force
$logo = Join-Path $root 'assets\icons\nysrf-256.png'
if (Test-Path $logo) { Copy-Item $logo $stage -Force }
Copy-Item (Join-Path $inst 'uninstall.ps1') $stage -Force
Copy-Item (Join-Path $inst 'README.txt')    $stage -Force

# ---------- 统计 ----------
Write-Host ''
Write-Host ('=== 打包 nysrf ' + $Version + ' ===') -ForegroundColor Cyan
Get-ChildItem $payload -Recurse -File | Sort-Object FullName | ForEach-Object {
  $relPath = $_.FullName.Substring($payload.Length + 1)
  Write-Host ('  {0,-34} {1,10:N0} B' -f $relPath, $_.Length)
}
$total = (Get-ChildItem $stage -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ('  合计 ' + [math]::Round($total / 1MB, 1) + ' MB')

# ---------- 压缩 ----------
$zip = Join-Path $distRoot ('nysrf-' + $Version + '.zip')
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal
Write-Host ''
Write-Host ('ZIP: ' + $zip + '  (' + [math]::Round((Get-Item $zip).Length / 1MB, 1) + ' MB)') -ForegroundColor Green
if (-not $KeepFolder) {
  Remove-Item $stage -Recurse -Force
  Write-Host '（中间目录已清理，只留 ZIP；要看内容加 -KeepFolder）'
}
