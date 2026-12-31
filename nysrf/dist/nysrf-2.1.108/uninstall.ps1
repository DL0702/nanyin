#Requires -Version 5.1
<#
  nysrf 拼音输入法 - 卸载脚本
  与 install.ps1 对称：反注册 TSF、删自启动与"程序和功能"条目、删文件、结束引擎。
  用户词表（userdict.txt / userwords.txt = 自学习积累的词）会先备份到
  %LOCALAPPDATA%\nysrf-backup\，免得辛苦养出来的词频一起没了。
  保持纯 ASCII。
#>
param(
  [string]$InstallDir = (Join-Path $env:ProgramFiles 'nysrf'),
  [switch]$KeepUserWords,
  [switch]$DeleteUserData,
  [switch]$NoPause
)

$ErrorActionPreference = 'Continue'
$logPath = Join-Path $env:TEMP 'nysrf-uninstall.log'
try { Start-Transcript -Path $logPath -Force | Out-Null } catch { }
$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$runKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run'
$arpKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\nysrf'
$sys32 = Join-Path $env:SystemRoot 'System32'
$syswow = Join-Path $env:SystemRoot 'SysWOW64'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
  Write-Host '需要管理员权限，正在请求提权（请在 UAC 弹窗点“是”）...'
  Start-Process powershell.exe -Verb RunAs -Wait -ArgumentList @(
    '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"')
  )
  exit
}

Write-Host '=== nysrf 拼音输入法 卸载 ===' -ForegroundColor Cyan

# ---------- 1) 反注册 ----------
Write-Host ''
Write-Host '[1/4] 反注册输入法...'
if (Test-Path (Join-Path $sys32 'nysrf.dll')) {
  & (Join-Path $sys32 'regsvr32.exe') /u /s (Join-Path $sys32 'nysrf.dll')
  Write-Host '      64 位已反注册'
}
if (Test-Path (Join-Path $syswow 'nysrf.dll')) {
  & (Join-Path $syswow 'regsvr32.exe') /u /s (Join-Path $syswow 'nysrf.dll')
  Write-Host '      32 位已反注册'
}
# 兜底：DllUnregisterServer 认的 CLSID 与 TIP 树
foreach ($k in @("HKLM:\SOFTWARE\Classes\CLSID\$clsid", "HKLM:\SOFTWARE\Microsoft\CTF\TIP\$clsid", "HKCU:\SOFTWARE\Microsoft\CTF\TIP\$clsid")) {
  if (Test-Path $k) { Remove-Item $k -Recurse -Force -ErrorAction SilentlyContinue; Write-Host ('      清理 ' + $k) }
}

# ---------- 2) 结束引擎 ----------
Write-Host ''
Write-Host '[2/4] 结束引擎...'
# 先停掉看门狗并删除计划任务，否则它会在卸载后把服务端重新拉起
Get-Process nysrf_watchdog -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
for ($i = 0; $i -lt 20; $i++) {
  if (-not (Get-Process nysrf_watchdog -ErrorAction SilentlyContinue)) { break }
  Start-Sleep -Milliseconds 200
}
try { Unregister-ScheduledTask -TaskName 'nysrf_watchdog' -Confirm:$false -ErrorAction SilentlyContinue } catch { }
try { Unregister-ScheduledTask -TaskName 'nysrf_server_watchdog' -Confirm:$false -ErrorAction SilentlyContinue } catch { }

Get-Process nysrf_server -ErrorAction SilentlyContinue | ForEach-Object {
  Write-Host ('      结束 pid ' + $_.Id)
  Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
}
Start-Sleep -Milliseconds 500

# ---------- 3) 备份用户词表 + 删文件 ----------
Write-Host ''
Write-Host '[3/4] 清理文件...'
$userDataDir = Join-Path $env:APPDATA 'nysrf'
if (-not $KeepUserWords) {
  $backup = Join-Path $env:LOCALAPPDATA 'nysrf-backup'
  if (-not (Test-Path $backup)) { New-Item -ItemType Directory -Path $backup -Force | Out-Null }
  # 学习产物现在在 %APPDATA%\nysrf（用户可写）；旧版本在 $InstallDir，两处都照顾到。
  foreach ($n in @('userdict.txt', 'userwords.txt', 'user_bigram.bin')) {
    foreach ($d in @($userDataDir, $InstallDir)) {
      if (-not $d) { continue }
      $p = Join-Path $d $n
      if (Test-Path $p) { Copy-Item $p (Join-Path $backup $n) -Force; Write-Host ('      已备份 ' + $n + ' -> ' + $backup) }
    }
  }
  # 注意：这里**只备份不删除** —— 学习记忆是否删除，由最后 [5/5] 的询问决定。
}
foreach ($p in @((Join-Path $sys32 'nysrf.dll'), (Join-Path $syswow 'nysrf.dll'))) {
  if (Test-Path $p) { Remove-Item $p -Force -ErrorAction SilentlyContinue; Write-Host ('      删除 ' + $p) }
}

# 删除快捷方式（开始菜单 + 桌面）
$shortcuts = @(
  (Join-Path (Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs') 'nysrf 拼音输入法.lnk'),
  (Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'nysrf 拼音输入法.lnk'),
  (Join-Path (Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs') 'nysrf 设置.lnk')
)
foreach ($sc in $shortcuts) {
  if (Test-Path $sc) { Remove-Item $sc -Force -ErrorAction SilentlyContinue; Write-Host ('      删除快捷方式 ' + $sc) }
}

# 被占用的 DLL：安排到下次重启时由会话管理器删除
# （TSF 宿主进程加载着 nysrf.dll，卸载时删不掉；PendingFileRenameOperations
#   会在开机早期、任何用户登录之前执行，那时文件已不被占用。）
$pendingKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager'
$pendingName = 'PendingFileRenameOperations'
$still = @()
foreach ($p in @((Join-Path $sys32 'nysrf.dll'), (Join-Path $syswow 'nysrf.dll'))) {
  if (Test-Path $p) { $still += $p }
}
if ($still.Count -gt 0) {
  $ops = @()
  $existing = (Get-ItemProperty -Path $pendingKey -Name $pendingName -ErrorAction SilentlyContinue).$pendingName
  if ($existing) { $ops += $existing }
  foreach ($p in $still) {
    $ops += ('\??\' + $p)
    $ops += ''
  }
  try {
    Set-ItemProperty -Path $pendingKey -Name $pendingName -Value ([string[]]$ops) -Type MultiString -Force -ErrorAction Stop
    Write-Host ('      已安排重启后删除 ' + $still.Count + ' 个被占用的 DLL')
    foreach ($p in $still) { Write-Host ('        ' + $p) }
  } catch {
    Write-Warning ('      无法写入重启删除队列，请手动删除：' + ($still -join ', '))
  }
}
# watchdog 可能刚退出、文件还占着：单独重试删除，删不掉就安排重启删除
$wdLeft = @()
foreach ($n in @('nysrf_watchdog.exe', 'watchdog.exe')) {
  $f = Join-Path $InstallDir $n
  for ($i = 0; $i -lt 10; $i++) {
    if (-not (Test-Path $f)) { break }
    Remove-Item $f -Force -ErrorAction SilentlyContinue
    if (-not (Test-Path $f)) { break }
    Start-Sleep -Milliseconds 300
  }
  if (Test-Path $f) { $wdLeft += $f }
}
if (Test-Path $InstallDir) { Remove-Item $InstallDir -Recurse -Force -ErrorAction SilentlyContinue; Write-Host ('      删除 ' + $InstallDir) }
if ($wdLeft.Count -gt 0) {
  $ops2 = @()
  $ex2 = (Get-ItemProperty -Path $pendingKey -Name $pendingName -ErrorAction SilentlyContinue).$pendingName
  if ($ex2) { $ops2 += $ex2 }
  foreach ($f in $wdLeft) { $ops2 += ('\??\' + $f); $ops2 += '' }
  try {
    Set-ItemProperty -Path $pendingKey -Name $pendingName -Value ([string[]]$ops2) -Type MultiString -Force -ErrorAction Stop
    Write-Host ('      已安排重启后删除 ' + ($wdLeft -join ', '))
  } catch { Write-Warning ('      无法安排重启删除 watchdog：' + ($wdLeft -join ', ')) }
}

# ---------- 4) 自启动 + 卸载条目 ----------
Write-Host ''
Write-Host '[4/4] 清理自启动与卸载信息...'
if (Test-Path $runKey) { Remove-ItemProperty -Path $runKey -Name 'nysrf' -ErrorAction SilentlyContinue }
if (Test-Path $arpKey) { Remove-Item $arpKey -Recurse -Force -ErrorAction SilentlyContinue }

# ---------- 5) 询问是否删除用户设置与学习记忆 ----------
# 默认**保留**（重装后设置与记忆继续沿用）。加 -KeepUserWords 或非交互式运行时不询问、一律保留。
Write-Host ''
Write-Host '[5/5] 用户设置与学习记忆...'
$delUserData = $false
if ($DeleteUserData) {
  $delUserData = $true
} elseif (-not $KeepUserWords -and -not $NoPause) {
  try {
    if ([Environment]::UserInteractive) {
      Write-Host '      可选：是否同时删除**用户设置**（主题/布局/选择样式/开关…）与'
      Write-Host '            **学习记忆**（词频 / 自学习词表 / 用户 bigram 及其备份）。'
      Write-Host '            选 N（直接回车）则保留，日后重装可继续沿用。'
      $ans = Read-Host '      删除用户设置与学习记忆？(y/N)'
      if ($ans -and ($ans.Trim().ToLower() -in @('y', 'yes', '是', 'shi'))) { $delUserData = $true }
    }
  } catch { $delUserData = $false }
}
if ($delUserData) {
  foreach ($k in @('HKCU:\Software\nysrf')) {
    if (Test-Path $k) { Remove-Item $k -Recurse -Force -ErrorAction SilentlyContinue; Write-Host ('      已删除用户设置 ' + $k) }
  }
  $ud = Join-Path $env:APPDATA 'nysrf'
  if (Test-Path $ud) { Remove-Item $ud -Recurse -Force -ErrorAction SilentlyContinue; Write-Host ('      已删除学习记忆 ' + $ud) }
  $bk = Join-Path $env:LOCALAPPDATA 'nysrf-backup'
  if (Test-Path $bk) { Remove-Item $bk -Recurse -Force -ErrorAction SilentlyContinue; Write-Host ('      已删除学习备份 ' + $bk) }
  Write-Host '      （程序与词库、输入法注册已在前面步骤清理）'
} else {
  Write-Host '      已保留：用户设置 HKCU\Software\nysrf、学习记忆 %APPDATA%\nysrf、备份 %LOCALAPPDATA%\nysrf-backup'
}

Write-Host ''
Write-Host '=== 卸载完成 ===' -ForegroundColor Green
Write-Host '建议注销一次或重启，让 CTF 从输入法列表里移除 nysrf。'
try { Stop-Transcript | Out-Null } catch { }
