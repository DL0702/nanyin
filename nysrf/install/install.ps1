#Requires -Version 5.1
<#
  nysrf 拼音输入法 - 安装脚本

  做了什么：
    1) nysrf.dll -> C:\Windows\System32\nysrf.dll       （64 位程序用）
       nysrf.dll -> C:\Windows\SysWOW64\nysrf.dll       （32 位程序用，两者都要）
    2) nysrf_server.exe + 词库/字频/简繁/英文词表 + themes\ -> %ProgramFiles%\nysrf
    3) regsvr32 注册 TSF 输入法（DLL 自己走 ITfInputProcessorProfiles / ITfCategoryMgr，
       并打开"每用户启用位" —— 手写注册表键系统不认，必须走 COM API）
    4) 写登录自启动（HKLM Run）+ 控制面板"程序和功能"条目
    5) 立刻拉起引擎

  设计取舍：
    * 引擎（nysrf_server.exe）与数据文件必须**同目录**（引擎按自身目录找 dict.bin 等），
      而 DLL 必须放 System32/SysWOW64，所以两者分开放：DLL 在系统目录、引擎在
      %ProgramFiles%\nysrf。DLL 内的 [heal] 自愈会依次找
      %ProgramFiles%\nysrf\nysrf_server.exe、DLL 同目录、%LOCALAPPDATA%\nysrf，
      所以即使引擎没起来，下次按键也会被自动拉起；登录自启动是第二道保险。
    * 二进制已静态链接 CRT（/MT），无需安装 VC++ 运行库。
    * 本文件保持纯 ASCII（PowerShell 5.1 会把无 BOM 的 .ps1 当 ANSI 解码）。

  用法：右键"使用 PowerShell 运行"，或在 PowerShell 里执行：
        powershell -ExecutionPolicy Bypass -File install.ps1
        （会弹一次 UAC）
  卸载：同目录的 uninstall.ps1
#>
param(
  [string]$InstallDir = (Join-Path $env:ProgramFiles 'nysrf')
)

$ErrorActionPreference = 'Stop'

# 版本号来自包内 version.txt（打包时自动递增），没有就用内置默认
$versionFile = Join-Path $PSScriptRoot 'version.txt'
if (Test-Path $versionFile) { $DisplayVersion = (Get-Content $versionFile -TotalCount 1).Trim() } else { $DisplayVersion = '1.0.1' }

# 路径归一化：图形界面通过 NYSRF_INSTALL_DIR 传目录（避免命令行引号被末尾反斜杠吃掉，
# 例如 "D:\" 会被解析成 D:" 导致"路径中具有非法字符"）。
# 盘符根（D:\）自动落到 D:\nysrf，避免把词库/皮肤直接倒进分区根目录。
if ($env:NYSRF_INSTALL_DIR) { $InstallDir = $env:NYSRF_INSTALL_DIR }
$InstallDir = $InstallDir.Trim().Trim('"').Trim()
if ($InstallDir -match '^[A-Za-z]:[\\/]?$') { $InstallDir = $InstallDir.TrimEnd('\', '/') + '\nysrf' }
$InstallDir = $InstallDir.TrimEnd('\', '/')
if ([string]::IsNullOrWhiteSpace($InstallDir)) { $InstallDir = (Join-Path $env:ProgramFiles 'nysrf') }
$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$runKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run'
$runKeyHkcu = 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run'
$arpKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\nysrf'

# ---------- 自提权 ----------
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
  Write-Host '需要管理员权限，正在请求提权（请在 UAC 弹窗点“是”）...'
  Start-Process powershell.exe -Verb RunAs -Wait -ArgumentList @(
    '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'), '-InstallDir', ('"' + $InstallDir + '"')
  )
  # 提权子进程的输出抓不到，所以让它记日志，这里回显一份
  $lg = Join-Path $env:TEMP 'nysrf-install.log'
  if (Test-Path $lg) {
    Write-Host ''
    Write-Host ('--- 提权进程日志 (' + $lg + ') ---')
    Get-Content $lg -Encoding UTF8 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host ('  ' + $_) }
  }
  exit
}

# 全程记日志：提权窗口一闪而过也能复盘，用户报问题时把这个文件发回来即可
$logPath = Join-Path $env:TEMP 'nysrf-install.log'
try { Start-Transcript -Path $logPath -Force | Out-Null } catch { }
trap {
  Write-Host ''
  Write-Host ('安装失败：' + $_.Exception.Message) -ForegroundColor Red
  Write-Host ('详细日志：' + $logPath)
  if ($extracted) { Remove-Item $extracted -Recurse -Force -ErrorAction SilentlyContinue }
try { Stop-Transcript | Out-Null } catch { }
  if (-not $env:NYSRF_NO_PAUSE) { Read-Host '按回车关闭' }
  exit 1
}

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
# 载荷两种形态都支持：
#   payload\       —— ZIP 绿色包（解压后的目录结构）
#   payload.zip    —— 自解压 EXE 版（IExpress 不支持子目录，所以打包成一个 ZIP 在这里展开）
$payload = Join-Path $root 'payload'
$payloadZip = Join-Path $root 'payload.zip'
$extracted = $null
if (-not (Test-Path $payload) -and (Test-Path $payloadZip)) {
  $extracted = Join-Path $env:TEMP ('nysrf-payload-' + [guid]::NewGuid().ToString('N'))
  Expand-Archive -Path $payloadZip -DestinationPath $extracted -Force
  $payload = Join-Path $extracted 'payload'
  Write-Host ('  展开载荷 -> ' + $payload)
}
$sys32 = Join-Path $env:SystemRoot 'System32'
$syswow = Join-Path $env:SystemRoot 'SysWOW64'

# 覆盖一个可能正被进程加载的 DLL。
# 为什么需要：资源管理器/浏览器等进程已经加载了旧的 nysrf.dll，Windows 不允许覆盖这种
# 文件（"正由另一进程使用"）。但**允许改名** —— 所以先改名让位、再写新的，旧文件交给
# 重启后删除（PendingFileRenameOperations）。首次安装在干净系统上走不到这个分支。
function Install-Dll([string]$src, [string]$dst) {
  # 安全替换：先拷到临时文件 -> 校验大小 -> 备份旧文件 -> 原子移动 -> 失败回滚。
  # 绝不能"先删/改名再拷"：目标被占用时 Copy 失败，旧文件已改名，
  # 结果 System32\nysrf.dll 直接消失，所有 64 位程序都打不出中文（已复现两次）。
  $tmp = $dst + '.new'
  $bak = $null
  try {
    Copy-Item $src $tmp -Force -ErrorAction Stop
    if (-not (Test-Path $tmp)) { throw '临时文件未生成' }
    if ((Get-Item $tmp).Length -ne (Get-Item $src).Length) { throw '临时文件大小不符' }
  } catch {
    Remove-Item $tmp -Force -ErrorAction SilentlyContinue
    Write-Host ('     [dll] 拷贝临时文件失败（目标被占用？）：' + $_.Exception.Message) -ForegroundColor Yellow
    return 'locked'
  }
  if (Test-Path $dst) {
    try {
      $bak = $dst + '.old'
      Remove-Item $bak -Force -ErrorAction SilentlyContinue
      Rename-Item $dst $bak -Force -ErrorAction Stop
    } catch {
      $bak = $null
    }
  }
  try {
    Move-Item $tmp $dst -Force -ErrorAction Stop
    if (-not (Test-Path $dst)) { throw '替换后目标不存在' }
    if ($bak) { Remove-Item $bak -Force -ErrorAction SilentlyContinue }
    return 'ok'
  } catch {
    Remove-Item $tmp -Force -ErrorAction SilentlyContinue
    # 回滚：把备份改回来，绝不能留空
    if ($bak -and (Test-Path $bak) -and -not (Test-Path $dst)) {
      Rename-Item $bak $dst -Force -ErrorAction SilentlyContinue
      Write-Host '     [dll] 替换失败，已回滚旧文件' -ForegroundColor Yellow
    }
    return 'locked'
  }
}

Write-Host '=== nysrf 拼音输入法 安装 ===' -ForegroundColor Cyan
Write-Host ("  包目录   : " + $root)
Write-Host ("  安装目录 : " + $InstallDir)

# ---------- 校验 ----------
$dll64 = Join-Path $payload 'nysrf64.dll'
$dll32 = Join-Path $payload 'nysrf32.dll'
$exe = Join-Path $payload 'nysrf_server.exe'
if (-not (Test-Path $dll64)) { throw ("缺少 " + $dll64) }
if (-not (Test-Path $exe)) { throw ("缺少 " + $exe) }
if (-not (Test-Path $dll32)) { Write-Warning '没有 32 位 DLL，32 位程序将无法使用中文输入' }

# ---------- 1) TSF DLL ----------
Write-Host ''
Write-Host '[1/5] 部署输入法 DLL...'
$r64 = Install-Dll $dll64 (Join-Path $sys32 'nysrf.dll')
Write-Host ('      System32\nysrf.dll  <- ' + (Get-Item $dll64).Length + ' B')
if (Test-Path $dll32) {
  $r32 = Install-Dll $dll32 (Join-Path $syswow 'nysrf.dll')
  Write-Host ('      SysWOW64\nysrf.dll  <- ' + (Get-Item $dll32).Length + ' B')
}

# ---------- 2) 引擎 + 数据 ----------
Write-Host ''
Write-Host '[2/5] 部署引擎与词库...'
if (-not (Test-Path $InstallDir)) { New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null }
  # 先停掉守护进程和旧引擎：守护进程会在几百毫秒内把引擎重新拉起，导致文件被占用
  # （实测安装失败：Copy-Item 报 nysrf_server.exe 正由另一进程使用）
  Get-Process nysrf_watchdog -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  try { Unregister-ScheduledTask -TaskName 'nysrf_watchdog' -Confirm:$false -ErrorAction SilentlyContinue } catch { }
  for ($i = 0; $i -lt 20; $i++) {
    $olds = Get-Process nysrf_server -ErrorAction SilentlyContinue
    if (-not $olds) { break }
    $olds | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300
  }
  # 复制带重试：进程刚退出时句柄可能还没释放
  # 升级时先清空 themes：主拷贝是 Copy-Item (payload\*) $InstallDir -Recurse，
  # 若 $InstallDir\themes 已存在，把 payload\themes 拷进去会变成 themes\themes，
  # 表现为升级后皮肤反而变少。所以先删再拷。
  $srcThemes = Join-Path $payload 'themes'
  $dstThemes = Join-Path $InstallDir 'themes'
  if ((Test-Path $srcThemes) -and (Test-Path $dstThemes)) {
    Remove-Item $dstThemes -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host '      已清空旧 themes（避免嵌套）'
  }
  $copied = $false
  for ($i = 0; $i -lt 10; $i++) {
    try {
      Copy-Item (Join-Path $payload '*') $InstallDir -Recurse -Force -ErrorAction Stop
      $copied = $true
      break
    } catch {
      Start-Sleep -Milliseconds 500
    }
  }
  if (-not $copied) { throw '复制引擎文件失败（文件仍被占用），请重启后重试' }
# payload 里那份 dll 只是给安装用的，装完不需要留在程序目录
Remove-Item (Join-Path $InstallDir 'watchdog.exe') -Force -ErrorAction SilentlyContinue  # 旧版本残留名
foreach ($n in @('nysrf64.dll', 'nysrf32.dll')) {
  $p = Join-Path $InstallDir $n
  if (Test-Path $p) { Remove-Item $p -Force }
}
# 安装脚本自己也复制过去：用自解压 EXE 安装时，解压出来的临时目录随后会被删掉，
# "程序和功能"里的卸载入口必须指向一个长期存在的路径。
foreach ($n in @('install.ps1', 'uninstall.ps1', 'README.txt')) {
  $p = Join-Path $root $n
  if (Test-Path $p) { Copy-Item $p $InstallDir -Force }
}
# 用户学习产物（词频 / 自学习词表 / 用户 bigram）现在写在**用户可写**的 %APPDATA%\nysrf。
# 旧版本写在这里（%ProgramFiles%\nysrf），普通用户身份运行的引擎根本写不进去 —— 等于学不了；
# 所以这里把老位置已有数据迁移过去，然后清掉旧文件（否则会被误当成在用）。
$userDataDir = Join-Path $env:APPDATA 'nysrf'
if (-not (Test-Path $userDataDir)) { New-Item -ItemType Directory -Path $userDataDir -Force | Out-Null }
foreach ($n in @('userdict.txt', 'userwords.txt', 'user_bigram.bin')) {
  $old = Join-Path $InstallDir $n
  $new = Join-Path $userDataDir $n
  if ((Test-Path $old) -and -not (Test-Path $new)) {
    Copy-Item $old $new -Force
    Write-Host ('      迁移旧学习数据 ' + $n + ' -> ' + $userDataDir)
  }
  if (Test-Path $old) { Remove-Item $old -Force -ErrorAction SilentlyContinue }
}

# 卸载时会把学习数据备份到 %LOCALAPPDATA%\nysrf-backup（见 uninstall.ps1）。
# 若是"卸载后重装"而用户数据目录还是空的，就从备份恢复 —— 否则辛苦养的词频会白丢。
$backupDir = Join-Path $env:LOCALAPPDATA 'nysrf-backup'
if (Test-Path $backupDir) {
  foreach ($n in @('userdict.txt', 'userwords.txt', 'user_bigram.bin')) {
    $bak = Join-Path $backupDir $n
    $cur = Join-Path $userDataDir $n
    # 只认有实质内容的备份（空文件是 5-8 字节的 BOM/换行）
    if ((Test-Path $bak) -and ((Get-Item $bak).Length -gt 8) -and -not (Test-Path $cur)) {
      Copy-Item $bak $cur -Force
      Write-Host ('      从卸载备份恢复学习数据 ' + $n + ' -> ' + $userDataDir)
    }
  }
}
Write-Host ('      ' + $InstallDir)
Get-ChildItem $InstallDir | ForEach-Object { Write-Host ('        ' + $_.Name) }

# ---------- 3) 注册 ----------
Write-Host ''
Write-Host '[3/5] 注册输入法（regsvr32）...'
$regsvr = Join-Path $sys32 'regsvr32.exe'
& $regsvr /s (Join-Path $sys32 'nysrf.dll') 2>$null
# 不用 $LASTEXITCODE 判定：regsvr32 在某些情况下根本不设置它（实测为空），
# 会误报失败。改看注册结果 —— DLL 的 DllRegisterServer 写完 CLSID 才算成功。
if (Test-Path ('HKLM:\SOFTWARE\Classes\CLSID\' + $clsid + '\InprocServer32')) {
  Write-Host '      64 位 OK'
} else {
  throw '注册失败：CLSID\InprocServer32 没写进去（regsvr32 被拦了？）'
}
# ---------- 版本化 DLL 路径（自动完成，不需要用户另跑命令）----------
# 为什么要这一步：
#   Windows 按**路径**缓存已加载的模块。如果安装时总是把 DLL 写成
#   C:\Windows\System32\nysrf.dll 这个固定名字，那么：
#     · 磁盘上的 nysrf.dll 被替换后，已经运行的程序仍然用内存里的旧代码；
#     · 于是每次升级都得让用户重启所有程序，否则"改了但没生效"。
#   搜狗的做法是装到带版本号的路径，升级后改注册表指向新路径，这样新启动的进程
#   自动拿到新版、老进程继续用旧版，互不干扰。
#   这里在安装时就把 DLL 复制成 nysrf_<版本>.dll，并把 InprocServer32 指过去。
#   注意必须在 regsvr32 之后执行 —— regsvr32 会把 InprocServer32 写回固定名。
$ver = $null
try {
  $verFileCandidates = @(
    (Join-Path $PSScriptRoot 'version.txt'),
    (Join-Path (Split-Path $PSScriptRoot -Parent) 'tools\version.txt')
  )
  foreach ($vf in $verFileCandidates) {
    if (Test-Path -LiteralPath $vf) { $ver = (Get-Content -LiteralPath $vf -Raw).Trim(); break }
  }
} catch { }
if ([string]::IsNullOrWhiteSpace($ver)) { $ver = '2.1.72' }
$verName = 'nysrf_' + ($ver -replace '\.', '_') + '.dll'
$verPath64 = Join-Path $sys32 $verName
$verPath32 = Join-Path $syswow $verName

# 源文件取刚装好的那份（已签名）
$src64 = Join-Path $sys32 'nysrf.dll'
$src32 = Join-Path $syswow 'nysrf.dll'
$copied64 = $false
$copied32 = $false
try {
  if (Test-Path -LiteralPath $src64) {
    Copy-Item -LiteralPath $src64 -Destination $verPath64 -Force -ErrorAction SilentlyContinue
    $copied64 = Test-Path -LiteralPath $verPath64
  }
} catch { }
try {
  if (Test-Path -LiteralPath $src32) {
    Copy-Item -LiteralPath $src32 -Destination $verPath32 -Force -ErrorAction SilentlyContinue
    $copied32 = Test-Path -LiteralPath $verPath32
  }
} catch { }

# 同版本重装：版本化文件正被进程加载，Copy-Item 会失败（EA 吞掉）——但目标本来就在，直接使用它
if (-not $copied64 -and (Test-Path -LiteralPath $verPath64)) { $copied64 = $true }
if (-not $copied32 -and (Test-Path -LiteralPath $verPath32)) { $copied32 = $true }

if ($copied64) {
  try {
    Set-ItemProperty -Path ('HKLM:\Software\Classes\CLSID\' + $clsid + '\InprocServer32') -Name '(default)' -Value $verPath64 -ErrorAction Stop
    Write-Host ('      版本化路径 = ' + $verPath64)
  } catch {
    Write-Warning ('      版本化路径写入失败（不影响本次安装）: ' + $_.Exception.Message)
  }
} else {
  Write-Warning '      版本化 DLL 复制失败，继续使用固定路径 nysrf.dll'
}
if ($copied32) {
  try {
    Set-ItemProperty -Path ('HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\' + $clsid + '\InprocServer32') -Name '(default)' -Value $verPath32 -ErrorAction SilentlyContinue
  } catch { }
}

if (Test-Path (Join-Path $syswow 'nysrf.dll')) {
  $regsvr32 = Join-Path $syswow 'regsvr32.exe'
  & $regsvr32 /s (Join-Path $syswow 'nysrf.dll') 2>$null
  # 同上，别看退出码。另外 32 位进程写 HKCR 会被重定向到 WOW6432Node，所以两个视图都看
  $ok32 = (Test-Path ('HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\' + $clsid + '\InprocServer32')) -or
          (Test-Path ('HKLM:\SOFTWARE\Classes\CLSID\' + $clsid + '\InprocServer32'))
  Write-Host ('      32 位 ' + $(if ($ok32) { 'OK' } else { '未写注册表，32 位程序可能用不了中文' }))

# regsvr32 会把 32 位 InprocServer32 写回固定名 SysWOW64\nysrf.dll —— 必须再写回版本化路径
if ($copied32) {
  try {
    Set-ItemProperty -Path ('HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\' + $clsid + '\InprocServer32') -Name '(default)' -Value $verPath32 -ErrorAction Stop
    Write-Host ('      32 位版本化路径 = ' + $verPath32)
  } catch {
    Write-Warning ('      32 位版本化路径写入失败: ' + $_.Exception.Message)
  }
}

# ---------- 当前用户启用位（提权 regsvr32 不一定写得到）----------
$profGuid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}'
foreach ($lang in @('0x00000804')) {
  $p = 'HKCU:\Software\Microsoft\CTF\TIP\' + $clsid + '\LanguageProfile\' + $lang + '\' + $profGuid
  try { New-Item -Path $p -Force | Out-Null; New-ItemProperty -Path $p -Name Enable -PropertyType DWord -Value 1 -Force | Out-Null } catch { }
}
Write-Host '      已写当前用户启用位'

# ---------- 常驻守护进程（登录启动，5 秒巡检）----------
$wdExe = Join-Path $InstallDir 'nysrf_watchdog.exe'
if (Test-Path $wdExe) {
  try {
    Unregister-ScheduledTask -TaskName 'nysrf_server_watchdog' -Confirm:$false -ErrorAction SilentlyContinue
    $wdAction = New-ScheduledTaskAction -Execute $wdExe
    $wdPrincipal = New-ScheduledTaskPrincipal -UserId ($env:USERDOMAIN + '\' + $env:USERNAME) -LogonType Interactive -RunLevel Highest
    $wdSettings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -MultipleInstances IgnoreNew -RestartCount 5 -RestartInterval (New-TimeSpan -Minutes 1)
    $wdTriggers = @((New-ScheduledTaskTrigger -AtLogOn), (New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(5) -RepetitionInterval (New-TimeSpan -Minutes 5)))
    Register-ScheduledTask -TaskName 'nysrf_watchdog' -Action $wdAction -Trigger $wdTriggers -Principal $wdPrincipal -Settings $wdSettings -Force | Out-Null
    Start-Process $wdExe -WindowStyle Hidden
    Write-Host '      守护进程已安装并启动'
  } catch { Write-Warning ('守护进程安装失败：' + $_.Exception.Message) }
}

# ---------- 导入自签名证书（让 UIAccess 签名在目标机可验证）----------
$certFile = Join-Path $payload 'nysrf-dev.cer'
if (Test-Path $certFile) {
  try {
    Import-Certificate -FilePath $certFile -CertStoreLocation 'Cert:\LocalMachine\Root' | Out-Null
    Import-Certificate -FilePath $certFile -CertStoreLocation 'Cert:\LocalMachine\TrustedPublisher' | Out-Null
    Write-Host '      已导入 nysrf 签名证书（Root + TrustedPublisher）'
  } catch { Write-Warning ('证书导入失败：' + $_.Exception.Message) }
}


# 让正在运行的 CTF 宿主（ctfmon.exe）重新读取输入法列表。
# 不做这一步的话，注册是我们这个新进程写的，而 ctfmon 缓存着旧的列表 —— 结果是
# Win+Space 里看不到刚装的输入法，要等到**下次登录**才出现（这就是"需要注销一次"的原因；
# 常见输入法安装包都会在这一步通知/重启 CTF，所以它们不需要注销）。
# 注意必须由 explorer 代启：从提权进程启动的 ctfmon 会变成高完整性进程。
$oldCtf = (Get-Process ctfmon -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if ($oldCtf) {
  Stop-Process -Id $oldCtf -Force -ErrorAction SilentlyContinue
  Start-Sleep -Seconds 1
}
if (-not (Get-Process ctfmon -ErrorAction SilentlyContinue)) {
  try { Start-Process explorer.exe -ArgumentList ($env:SystemRoot + '\System32\ctfmon.exe') -ErrorAction Stop } catch { }
  Start-Sleep -Seconds 2
}
$newCtf = (Get-Process ctfmon -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if ($newCtf -and $newCtf -ne $oldCtf) {
  Write-Host ('      CTF 已重载 (pid ' + $oldCtf + ' -> ' + $newCtf + ')，输入法列表立即生效，无需注销') -ForegroundColor Green
} else {
  Write-Warning 'CTF 未能重载；如果 Win+Space 里看不到 nysrf，注销一次即可'
}
}


# ---------- 4) 自启动 + 卸载信息 ----------
Write-Host ''
Write-Host '[4/5] 配置登录自启动与卸载信息...'
$serverExe = Join-Path $InstallDir 'nysrf_server.exe'
if (-not (Test-Path $runKey)) { New-Item -Path $runKey -Force | Out-Null }
New-ItemProperty -Path $runKey -Name 'nysrf' -Value ('"' + $serverExe + '"') -PropertyType String -Force | Out-Null
Write-Host '      自启动已写入 HKLM Run'

if (-not (Test-Path $arpKey)) { New-Item -Path $arpKey -Force | Out-Null }
New-ItemProperty -Path $arpKey -Name 'DisplayName'     -Value 'nysrf 拼音输入法' -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'DisplayIcon'   -Value (Join-Path $sys32 'nysrf.dll') -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'DisplayVersion'  -Value $DisplayVersion              -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'Publisher'       -Value 'nysrf'              -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'InstallLocation' -Value $InstallDir           -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'UninstallString' -Value ('"' + (Join-Path $InstallDir 'uninstall.exe') + '"') -PropertyType String -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'NoModify'        -Value 1 -PropertyType DWord -Force | Out-Null
New-ItemProperty -Path $arpKey -Name 'NoRepair'        -Value 1 -PropertyType DWord -Force | Out-Null
Write-Host '      已加入“程序和功能”'

# ---------- 5) 启动引擎 ----------
Write-Host ''
Write-Host '[5/5] 启动引擎...'
# 【关键】不要用当前（提权）进程直接起引擎：高完整性进程创建的命名管道，普通权限的
# 程序打不开 —— 后果是**所有普通程序都连不上引擎、中文全部退化成英文字母**
# （实测：提权启动后 e2e 全部 PermissionError）。交给 explorer 代启，它是以普通用户
# 身份运行的，拉起来的引擎就是普通权限，普通程序能正常连。
$started = $false
try {
  Start-Process explorer.exe -ArgumentList ('"' + $serverExe + '"') -ErrorAction Stop
  Start-Sleep -Seconds 3
  if (Get-Process nysrf_server -ErrorAction SilentlyContinue) { $started = $true }
} catch { }
if ($started) {
  $p = Get-Process nysrf_server | Select-Object -First 1
  Write-Host ('      nysrf_server 正在运行 (pid ' + $p.Id + ')')
} else {
  # explorer 代启失败时**不要**退而求其次直接起 —— 宁可不启动，也不能造出高完整性引擎
  Write-Warning '引擎本次未自动启动。注销或重启后会自动启动（已写入 Run 键）。'
}

# ---------- 设为默认输入法（所有界面，含 UWP）----------
# 两个层面都要设：
#   · TSF 层  InputMethodOverride -> 现代应用/搜索框
#   · IMM32 层 Preload 第 1 位     -> 传统程序/控制台
$immProfileGuid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}'
$immOverride = $clsid + $immProfileGuid
try {
  $up = 'HKCU:\Control Panel\International\User Profile'
  foreach ($lang in @('zh-Hans-CN', 'zh-CN')) {
    $k = Join-Path $up $lang
    if (-not (Test-Path $k)) { New-Item -Path $k -Force | Out-Null }
    Set-ItemProperty -Path $k -Name 'InputMethodOverride' -Value $immOverride -Force
  }
  Write-Host ('      已设置默认输入法（TSF）: ' + $immOverride)
} catch { Write-Warning ('      设置 TSF 默认输入法失败: ' + $_.Exception.Message) }
try {
  $hkcuTip = "HKCU:\SOFTWARE\Microsoft\CTF\TIP\$clsid\LanguageProfile\0x00000804\$immProfileGuid"
  if (-not (Test-Path $hkcuTip)) { New-Item -Path $hkcuTip -Force | Out-Null }
  Set-ItemProperty -Path $hkcuTip -Name 'Enable' -Value 1 -Type DWord -Force
  Write-Host '      nysrf LanguageProfile 已启用'
} catch { }

# 【关键】InputMethodOverride 只是提示，真正决定默认的是
# User Profile\<lang> 下 "0804:<clsid><guid>" 的数值 —— 最小的那个才是默认。
# 所以把 nysrf 的值改成 1，其余项相对顺序后移。
try {
  $upKey = 'HKCU:\Control Panel\International\User Profile\zh-Hans-CN'
  if (Test-Path $upKey) {
    $oursName = '0804:' + $immOverride
    $props = (Get-ItemProperty $upKey).PSObject.Properties |
             Where-Object { $_.Name -match '^0804:' }
    $others = @()
    foreach ($p2 in $props) {
      if ($p2.Name -ne $oursName) { $others += @{ Name = $p2.Name; Order = [int]$p2.Value } }
    }
    $others = $others | Sort-Object { $_.Order }
    Set-ItemProperty -Path $upKey -Name $oursName -Value 1 -Type DWord -Force
    $idx = 2
    foreach ($o in $others) {
      Set-ItemProperty -Path $upKey -Name $o.Name -Value $idx -Type DWord -Force
      $idx++
    }
    Write-Host ('      已把 nysrf 排到输入法列表第 1 位（其余 ' + ($others.Count) + ' 项后移）')
  }
} catch { Write-Warning ('      排默认输入法失败: ' + $_.Exception.Message) }

# ---------- 创建快捷方式（开始菜单 + 桌面）----------
Write-Host ''
Write-Host '[附] 创建快捷方式...'
try {
  $ws = New-Object -ComObject WScript.Shell
  $smDir = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs'
  $deskDir = [Environment]::GetFolderPath('CommonDesktopDirectory')
  $targets = @(
    @{ Dir = $smDir;   Name = 'nysrf 拼音输入法.lnk' },
    @{ Dir = $deskDir; Name = 'nysrf 拼音输入法.lnk' }
  )
  foreach ($t in $targets) {
    if (-not (Test-Path $t.Dir)) { continue }
    $lnkPath = Join-Path $t.Dir $t.Name
    $lnk = $ws.CreateShortcut($lnkPath)
    $lnk.TargetPath = $serverExe
    $lnk.WorkingDirectory = $InstallDir
    $lnk.Description = 'nysrf 拼音输入法（托盘程序：右键托盘图标可打开设置/切换皮肤）'
    $lnk.IconLocation = ($serverExe + ',0')
    $lnk.Save()
    Write-Host ('      ' + $lnkPath)
  }
  # 开始菜单额外一个「设置」入口：带 --settings 参数，运行中的实例会直接弹设置窗
  $setLnk = Join-Path $smDir 'nysrf 设置.lnk'
  $l2 = $ws.CreateShortcut($setLnk)
  $l2.TargetPath = $serverExe
  $l2.Arguments = '--settings'
  $l2.WorkingDirectory = $InstallDir
  $l2.Description = '打开 nysrf 拼音输入法的设置界面'
  $l2.IconLocation = ($serverExe + ',0')
  $l2.Save()
  Write-Host ('      ' + $setLnk)
  [System.Runtime.InteropServices.Marshal]::ReleaseComObject($ws) | Out-Null
} catch {
  Write-Warning ('      创建快捷方式失败：' + $_.Exception.Message)
}

# ---------- 清理旧自启项 + 自检 ----------
# 开发时在 G:\nysrf\build\Release 里跑过引擎，AutostartOn() 会把该路径写进 HKCU Run；
# G 盘开机（尤其非系统盘）可能还没就绪，导致登录时引擎起不来 —— 表现就是"打不出中文"。
# 安装器统一用 HKLM Run（所有用户、且指向安装目录），所以把 HKCU 的项清掉。
try {
  $hkcuRun = Get-ItemProperty -Path $runKeyHkcu -Name nysrf -ErrorAction SilentlyContinue
  if ($hkcuRun) {
    Remove-ItemProperty -Path $runKeyHkcu -Name nysrf -Force -ErrorAction SilentlyContinue
    Write-Host '     已清除 HKCU 下的旧自启项'
  }
} catch { }

Write-Host ''
Write-Host '[自检]'
$hk = Get-ItemProperty -Path $runKey -Name nysrf -ErrorAction SilentlyContinue
if ($hk) { Write-Host ('   HKLM 自启 = ' + $hk.nysrf) } else { Write-Warning '   HKLM 自启项缺失！' }
$pipeOk = $false
try { $pipeOk = Test-Path '\\.\pipe\nysrf-ipc' } catch { }
Write-Host ('   引擎管道 = ' + $(if ($pipeOk) { 'OK' } else { '未就绪（注销/重启后自动起来）' }))
$d64 = 'C:\Windows\System32\nysrf.dll'


# ---------- 收尾（主题文件 / 目录联接 / 权限）----------
try {
  $pdRoot = Join-Path $env:ProgramData 'nysrf'
  if (-not [string]::IsNullOrWhiteSpace($pdRoot)) {
    New-Item -ItemType Directory -Force -Path $pdRoot -ErrorAction SilentlyContinue | Out-Null
    $tn = ''
    try { $tn = (Get-ItemProperty 'HKCU:\Software\nysrf' -Name theme -ErrorAction Stop).theme } catch { }
    if ([string]::IsNullOrWhiteSpace($tn)) { $tn = '01-classic-blue' }
    [System.IO.File]::WriteAllText((Join-Path $pdRoot 'theme.txt'), $tn, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host '     [finalize] theme.txt 已写入'
  }
} catch { Write-Host ('     [finalize] theme.txt 失败: ' + $_.Exception.Message) }

try {
  $link = Join-Path $env:ProgramFiles 'nysrf'
  if (-not [string]::IsNullOrWhiteSpace($link)) {
    if (-not [string]::Equals($link.TrimEnd('\'), $InstallDir.TrimEnd('\'), [StringComparison]::OrdinalIgnoreCase)) {
      if (Test-Path -LiteralPath $link) { Remove-Item -LiteralPath $link -Recurse -Force -ErrorAction SilentlyContinue }
      & cmd /c "mklink /J ""$link"" ""$InstallDir""" 2>&1 | Out-Null
    }
    Write-Host '     [finalize] 目录联接就绪'
  }
} catch { Write-Host ('     [finalize] 联接失败: ' + $_.Exception.Message) }

try {
  if (Test-Path -LiteralPath $InstallDir) {
    & icacls $InstallDir /grant '*S-1-15-2-1:(OI)(CI)RX' 2>&1 | Out-Null
    & icacls $InstallDir /grant '*S-1-5-32-545:(OI)(CI)RX' 2>&1 | Out-Null
    Write-Host '     [finalize] 权限已配置'
  }
} catch { }

# 版次收尾-版本化：安装过程中 CTF 的某些操作会把 InprocServer32 写回固定名
# （实测：写完版本化路径后，写 HKCU\...\CTF\TIP\...\Enable 时被重置回固定名）。
# 固定名会让新进程加载旧代码 —— 所以最后再确认写回版本化路径。
if ($copied64 -and (Test-Path -LiteralPath $verPath64)) {
  try {
    Set-ItemProperty -Path ('HKLM:\Software\Classes\CLSID\' + $clsid + '\InprocServer32') -Name '(default)' -Value $verPath64 -ErrorAction Stop
  } catch { Write-Warning ('      最终版本化路径(64)写入失败: ' + $_.Exception.Message) }
}
if ($copied32 -and (Test-Path -LiteralPath $verPath32)) {
  try {
    Set-ItemProperty -Path ('HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\' + $clsid + '\InprocServer32') -Name '(default)' -Value $verPath32 -ErrorAction Stop
  } catch { Write-Warning ('      最终版本化路径(32)写入失败: ' + $_.Exception.Message) }
}

Write-Host ''
[System.IO.File]::WriteAllText('C:\ProgramData\nysrf\install-done.txt', (Get-Date).ToString('yyyy-MM-dd HH:mm:ss') + ' ' + $InstallDir)
Write-Host '=== 安装完成 ===' -ForegroundColor Green
Write-Host '接下来：'
Write-Host '  1) 按 Win+Space 切换输入法，选 "nysrf 拼音"'
Write-Host '  2) 如果列表里没有它，注销一次再登录'
Write-Host '  3) 卸载：运行本目录下的 uninstall.ps1'
if ($extracted) { Remove-Item $extracted -Recurse -Force -ErrorAction SilentlyContinue }
try { Stop-Transcript | Out-Null } catch { }


# NOTE: after install, run tools\deploy-versioned.ps1 -Version <ver>
