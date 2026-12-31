# deploy-local.ps1 —— 本地部署（把编译产物装到本机），自动按目标选对 DLL 位数。
#
# 为什么需要这个脚本：
#   曾经手工把 build\Release\nysrf.dll（x64）拷进 C:\Windows\SysWOW64，
#   导致所有 32 位程序（润工作 Rwork3.0、微信旧版等）加载 DLL 失败、
#   输入法完全不存在（表现为"这个软件里打不出中文"），排查了很久。
#
#   规则很简单，别再弄错：
#     System32\nysrf.dll  ←  x64 版本（build\Release\nysrf.dll）
#     SysWOW64\nysrf.dll  ←  x86 版本（build32\Release\nysrf.dll）
#
# 用法（需要管理员）：右键「使用 PowerShell 运行」
param(
  [string]$InstallDir = 'D:\nysrf'
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path (Join-Path $repo 'build'))) { $repo = 'G:\nysrf' }

function Machine([string]$p) {
  if (-not (Test-Path $p)) { return 'missing' }
  $fs = [System.IO.File]::OpenRead($p)
  try {
    $br = New-Object System.IO.BinaryReader($fs)
    $fs.Position = 0x3C
    $off = $br.ReadInt32()
    $fs.Position = $off + 4
    $m = $br.ReadUInt16()
    switch ($m) { 0x14C { return 'x86' } 0x8664 { return 'x64' } default { return ('0x{0:X}' -f $m) } }
  } finally { $fs.Close() }
}

$dll64 = Join-Path $repo 'build\Release\nysrf.dll'
$dll32 = Join-Path $repo 'build32\Release\nysrf.dll'
$exe   = Join-Path $repo 'build\Release\nysrf_server.exe'

Write-Host '=== 位数自检 ==='
$m64 = Machine $dll64
$m32 = Machine $dll32
Write-Host ("  build\Release\nysrf.dll   = " + $m64 + $(if ($m64 -ne 'x64') { '   ✗ 必须是 x64！' } else { '   ✓' }))
Write-Host ("  build32\Release\nysrf.dll = " + $m32 + $(if ($m32 -ne 'x86') { '   ✗ 必须是 x86！' } else { '   ✓' }))
if ($m64 -ne 'x64' -or $m32 -ne 'x86') { Write-Host '  位数不对，中止。请分别编译 build / build32 后再部署。'; exit 1 }

Write-Host ''
Write-Host '=== 停掉占用进程 ==='
foreach ($n in @('nysrf_server', 'nysrf_watchdog', 'SearchApp', 'StartMenuExperienceHost', 'ShellExperienceHost', 'TextInputHost')) {
  Get-Process $n -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  Write-Host ("  停 " + $n)
}
Start-Sleep -Milliseconds 1500

Write-Host ''
Write-Host '=== 部署 ==='
$sys32  = Join-Path $env:SystemRoot 'System32'
$syswow = Join-Path $env:SystemRoot 'SysWOW64'
foreach ($pair in @(
    @($dll64, (Join-Path $sys32  'nysrf.dll'), 'System32 (x64)'),
    @($dll32, (Join-Path $syswow 'nysrf.dll'), 'SysWOW64 (x86)'),
    @($exe,   (Join-Path $InstallDir 'nysrf_server.exe'), '引擎 exe'))) {
  $src = $pair[0]; $dst = $pair[1]; $label = $pair[2]
  try {
    if (Test-Path $dst) { Rename-Item $dst ($dst + '.old' + (Get-Date -Format 'HHmmss')) -Force -ErrorAction SilentlyContinue }
    Copy-Item $src $dst -Force
    Write-Host ("  ✓ " + $label + "  <- " + (Split-Path $src -Leaf))
  } catch {
    Write-Host ("  ✗ " + $label + " : " + $_.Exception.Message)
  }
}

Write-Host ''
Write-Host '=== 部署后校验 ==='
Write-Host ("  System32\nysrf.dll  = " + (Machine (Join-Path $sys32  'nysrf.dll')))
Write-Host ("  SysWOW64\nysrf.dll  = " + (Machine (Join-Path $syswow 'nysrf.dll')))

Write-Host ''
Write-Host '=== 启动引擎 ==='
Start-Process explorer.exe -ArgumentList ('"' + (Join-Path $InstallDir 'nysrf_server.exe') + '"')
for ($i = 0; $i -lt 15; $i++) {
  Start-Sleep -Seconds 1
  if (Test-Path '\\.\pipe\nysrf-ipc') { break }
}
Write-Host ('  管道: ' + $(if (Test-Path '\\.\pipe\nysrf-ipc') { '✓ OK' } else { '✗ 未就绪' }))
Write-Host ''
Write-Host '完成。注意：已在运行的程序必须重启才会加载新 DLL。'
if (-not $env:NYSRF_NO_PAUSE) { Read-Host '按回车关闭' }
