# 统一部署脚本 —— 一条命令完成 构建产物 -> 签名 -> 安装 -> 注册 -> 重启引擎
#
# 为什么要有这个脚本（2026-12-04 的教训）：
#   我手动部署时反复「拷贝 -> 忘记签名」，导致：
#     · nysrf_server.exe 未签名 -> Start-Process 报 "A referral was returned from the server"
#     · nysrf_watchdog.exe 未签名 -> 它拉引擎时报 ShellExecuteEx err=8235
#     · 结果就是「突然又打不出中文」，而且每次都要排查半天
#   签名不是可选步骤 —— UIAccess 和 UAC 都依赖它，漏了就一定坏。
#   所以把签名写进流程里，用脚本保证「拷贝前一定签过」。
#
# 用法（需要管理员）：
#   powershell -ExecutionPolicy Bypass -File tools\deploy.ps1 -Version 2.1.76
#   powershell -ExecutionPolicy Bypass -File tools\deploy.ps1 -Version 2.1.76 -SkipBuild

param(
    [Parameter(Mandatory = $true)][string]$Version,
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$root = 'G:\nysrf'
$cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
        Where-Object { $_.Subject -match 'nysrf Dev Code Signing' } | Select-Object -First 1
if (-not $cert) { throw '找不到签名证书 CN=nysrf Dev Code Signing' }

function Step($m) { Write-Host ('[deploy] ' + $m) }
function Fail($m) { Write-Host ('[deploy] FAILED: ' + $m) -ForegroundColor Red; exit 1 }

# 签名 + 校验，任一步失败直接中止（绝不把未签名文件拷到安装目录）
function SignVerify([string]$path, [string]$label) {
    if (-not (Test-Path -LiteralPath $path)) { Fail ("missing " + $label + ": " + $path) }
    $null = Set-AuthenticodeSignature -FilePath $path -Certificate $cert -HashAlgorithm SHA256 -ErrorAction SilentlyContinue
    $status = (Get-AuthenticodeSignature -FilePath $path).Status
    if ($status -ne 'Valid') { Fail ($label + ' 签名失败: ' + $status) }
    Step ('signed ' + $label + ' = Valid')
}

# ---------- 1. 构建 ----------
if (-not $SkipBuild) {
    Step '1) 构建'
    Push-Location $root
    & cmd /c 'build.bat' 2>&1 | Out-Null
    $rc = $LASTEXITCODE
    Pop-Location
    if ($rc -ne 0) { Fail ('build.bat 失败 exit=' + $rc) }
    Step '   build.bat OK'
} else {
    Step '1) 跳过构建'
}

# ---------- 2. 签名（全部先签，签不过就停）----------
Step '2) 签名'
$serverSrc = Join-Path $root 'build\Release\nysrf_server.exe'
$watchSrc = Join-Path $root 'build\Release\watchdog.exe'
$dll64 = Join-Path $root 'build\Release\nysrf.dll'
$dll32 = Join-Path $root 'build32\Release\nysrf.dll'
SignVerify $serverSrc 'nysrf_server.exe'
SignVerify $watchSrc 'watchdog.exe'
SignVerify $dll64 'nysrf.dll (64)'
if (Test-Path $dll32) { SignVerify $dll32 'nysrf.dll (32)' }

# ---------- 3. 引擎：停 -> 拷 -> 启动 ----------
Step '3) 引擎'
Get-Process nysrf_watchdog -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Get-Process nysrf_server -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 1200
foreach ($dst in @('D:\nysrf\nysrf_server.exe', 'C:\Program Files\nysrf\nysrf_server.exe')) {
    Copy-Item $serverSrc $dst -Force
    SignVerify $dst ('server -> ' + $dst)
}
foreach ($dst in @('D:\nysrf\nysrf_watchdog.exe', 'C:\Program Files\nysrf\nysrf_watchdog.exe')) {
    Copy-Item $watchSrc $dst -Force
    SignVerify $dst ('watchdog -> ' + $dst)
}

# ---------- 4. DLL：版本化 + 注册 ----------
Step '4) DLL 版本化部署'
Push-Location $root
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\deploy-versioned.ps1') -Version $Version -NoSign | Out-Null
Pop-Location
$name = 'nysrf_' + ($Version -replace '\.', '_') + '.dll'
$regPath = (Get-ItemProperty 'HKLM:\Software\Classes\CLSID\{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}\InprocServer32' -Name '(default)').'(default)'
Step ('   InprocServer32 = ' + $regPath)
if ($regPath -notmatch [regex]::Escape($name)) { Fail ('注册表没指向 ' + $name) }

# ---------- 5. 启动引擎 ----------
Step '5) 启动引擎'
Start-Process 'C:\Program Files\nysrf\nysrf_watchdog.exe' -WorkingDirectory 'C:\Program Files\nysrf'
Start-Sleep -Seconds 10
$e = Get-Process nysrf_server -ErrorAction SilentlyContinue
if (-not $e) { Fail '引擎没起来（看 C:\ProgramData\nysrf\watchdog.log）' }
Step ('   engine pid=' + $e.Id)
if (-not (Test-Path '\\.\pipe\nysrf-ipc')) { Fail '管道不存在' }
Step '   pipe OK'

# ---------- 6. 冒烟测试 ----------
Step '6) 冒烟测试'
Push-Location $root
$bench = & 'D:\Python314\python.exe' 'tests\bench\bench-basic-118.py' 2>&1 | Out-String
Pop-Location
if ($bench -match '通过\s+(\d+)\s*/\s*(\d+)') {
    Step ('   bench ' + $Matches[1] + '/' + $Matches[2])
}
Step '完成'
