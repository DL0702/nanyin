# reset-ctf-registration.ps1 —— 必须以管理员运行（本机 UAC 为"不提示直接提升"）
#
# 用途：把 nysrf 输入法的注册恢复成"系统真正会装载"的状态。做四件事：
#   1) 移除非法的 IMM32 假布局 E0200804（"nysrf pinyin" → nysrf.ime 空透传件）
#      以及它在用户输入法列表 HKCU\Keyboard Layout\Preload 里的条目；
#   2) 恢复小狼毫被 swap 掉的 InprocServer32（→ weasel.dll）；
#   3) 彻底清掉 nysrf 的历史 CTF 状态（HKLM/HKCU 的 TIP 树 + Assemblies 缓存）；
#   4) 重新注册 nysrf TSF 输入法，并重启 ctfmon 让 CTF 重建状态。
#
# 所有被改动的注册表键都会先导出到 -BackupDir\<时间戳>\ ，可逐个 reg import 回滚。

[CmdletBinding()]
param(
  [string]$Dll       = 'G:\nysrf\build\Release\nysrf.dll',
  [string]$Dll32     = 'G:\nysrf\build32\Release\nysrf.dll',
  [string]$BackupDir = 'G:\nysrf-fix-backup'
)

$ErrorActionPreference = 'Stop'

$CLSID        = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$PROF         = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}'
$WEASEL_CLSID = '{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}'
$FAKE_LAYOUT  = 'E0200804'
$CTF_TIP      = "HKLM\SOFTWARE\Microsoft\CTF\TIP\$CLSID"
$CLSID_KEY    = "HKLM\SOFTWARE\Classes\CLSID\$CLSID"
$KL_KEY       = "HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\$FAKE_LAYOUT"

function Log($m) { Write-Host $m }
function Section($m) { Write-Host ''; Write-Host "==== $m ====" }

# ---------- 0) 备份 ----------
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$bk = Join-Path $BackupDir $stamp
New-Item -ItemType Directory -Force $bk | Out-Null
Section "备份到 $bk"

function Export-Key([string]$key, [string]$name) {
  $f = Join-Path $bk "$name.reg"
  & reg export $key $f /y 2>$null | Out-Null
  if (Test-Path $f) { Log "  [备份] $key" } else { Log "  [跳过] $key （不存在）" }
}

Export-Key $CTF_TIP                              'HKLM-nysrf-TIP'
Export-Key $CLSID_KEY                            'HKLM-nysrf-CLSID'
Export-Key 'HKCU\Software\Microsoft\CTF'         'HKCU-CTF'
Export-Key 'HKCU\Keyboard Layout'                'HKCU-KeyboardLayout'
Export-Key $KL_KEY                               'HKLM-E0200804'
Export-Key "HKLM\SOFTWARE\Classes\CLSID\$WEASEL_CLSID" 'HKLM-weasel-CLSID'

# ---------- 1) 移除非法 IMM32 假布局 ----------
Section '1) 移除非法 IMM32 假布局 E0200804'
if (Test-Path "HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\$FAKE_LAYOUT") {
  $k = Get-Item "HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\$FAKE_LAYOUT"
  Log ("  发现: Ime File='{0}' Layout Text='{1}'" -f $k.GetValue('Ime File'), $k.GetValue('Layout Text'))
  Remove-Item "HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\$FAKE_LAYOUT" -Recurse -Force
  Log '  已删除该键盘布局注册'
} else { Log '  （不存在，跳过）' }

$prePath = 'HKCU:\Keyboard Layout\Preload'
if (Test-Path $prePath) {
  $pre = Get-Item $prePath
  $items = @()
  foreach ($n in $pre.GetValueNames()) {
    $items += [pscustomobject]@{ Name = $n; Index = [int]$n; Value = [string]$pre.GetValue($n) }
  }
  Log '  当前 Preload:'
  $items | Sort-Object Index | ForEach-Object { Log ("    {0} = {1}" -f $_.Name, $_.Value) }
  $keep = $items | Where-Object { $_.Value -notmatch '^(?i)e0200804$' } | Sort-Object Index
  if ($keep.Count -ne $items.Count) {
    Remove-Item $prePath -Recurse -Force
    New-Item -Path $prePath -Force | Out-Null
    $i = 1
    foreach ($e in $keep) {
      New-ItemProperty -Path $prePath -Name "$i" -PropertyType String -Value $e.Value -Force | Out-Null
      $i++
    }
    Log '  已从用户输入法列表移除 e0200804 并重新编号：'
    $pre2 = Get-Item $prePath
    $pre2.GetValueNames() | Sort-Object { [int]$_ } | ForEach-Object { Log ("    {0} = {1}" -f $_, $pre2.GetValue($_)) }
  } else { Log '  Preload 中无 e0200804（跳过）' }
}

# ---------- 2) 恢复小狼毫 ----------
Section '2) 恢复小狼毫的 InprocServer32'
$wkey = "HKLM:\SOFTWARE\Classes\CLSID\$WEASEL_CLSID\InprocServer32"
if (Test-Path $wkey) {
  $cur = (Get-Item $wkey).GetValue('')
  Log "  当前 = $cur"
  $weasel = 'C:\Windows\system32\weasel.dll'
  if (Test-Path $weasel) {
    Set-ItemProperty -Path $wkey -Name '(default)' -Value $weasel
    Log "  已改回 = $weasel"
  } else { Log "  [警告] 找不到 $weasel，未改动" }
} else { Log '  （无此键，跳过）' }

# ---------- 3) 清除 nysrf 的历史 CTF 状态 ----------
Section '3) 清除 nysrf 历史 CTF 状态'

# 先把当前注册的 DLL 反注册掉（会跑 DllUnregisterServer，清 HKLM TIP + HKCR CLSID）
$curDll = $null
if (Test-Path "Registry::HKEY_CLASSES_ROOT\CLSID\$CLSID\InprocServer32") {
  $curDll = (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\CLSID\$CLSID\InprocServer32").'(default)'
}
if ($curDll -and (Test-Path $curDll)) {
  Log "  regsvr32 /u `"$curDll`""
  & regsvr32.exe /s /u "$curDll"
  Start-Sleep -Milliseconds 500
} else { Log "  （当前未注册或找不到 $curDll）" }

foreach ($p in @("HKLM:\SOFTWARE\Microsoft\CTF\TIP\$CLSID", "HKCU:\Software\Microsoft\CTF\TIP\$CLSID")) {
  if (Test-Path $p) { Remove-Item $p -Recurse -Force; Log "  已删除 $p" } else { Log "  （无）$p" }
}
# 清掉"当前生效的输入法程序集"缓存，避免 CTF 记着旧的 nysrf 状态（Windows 会自动重建）
$asm = 'HKCU:\Software\Microsoft\CTF\Assemblies'
if (Test-Path $asm) { Remove-Item $asm -Recurse -Force; Log '  已清空 HKCU\...\CTF\Assemblies（系统会自动重建）' }

# ---------- 4) 重新注册（x64 + x86） ----------
Section '4) 重新注册 nysrf TSF 输入法'
if (-not (Test-Path $Dll)) { throw "找不到 DLL: $Dll" }
# 就地注册：不要复制到 System32——那份一旦被已打开的程序加载为输入法就会被锁住、无法覆盖
& regsvr32.exe /s "$Dll"
Start-Sleep -Milliseconds 800
Log "  x64 regsvr32 `"$Dll`"  exit=$LASTEXITCODE"

# x86 那半：32 位程序只读 WOW6432Node，缺了它列表里会留一个永远加载不了的死档
if (Test-Path $Dll32) {
  & "$env:SystemRoot\SysWOW64\regsvr32.exe" /s "$Dll32"
  Start-Sleep -Milliseconds 800
  Log "  x86 regsvr32 `"$Dll32`"  exit=$LASTEXITCODE"
} else {
  Log "  [跳过 x86] 找不到 $Dll32（先跑 build.bat 生成 build32）"
}

# ---------- 5) 重启 ctfmon ----------
Section '5) 重启 ctfmon（强制 CTF 重建状态）'
$old = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
Log "  旧 pid: $old"
Stop-Process -Name ctfmon -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 3
$new = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
if (-not $new) {
  Start-Process "$env:SystemRoot\System32\ctfmon.exe"
  Start-Sleep -Seconds 3
  $new = (Get-Process ctfmon -ErrorAction SilentlyContinue).Id
}
Log "  新 pid: $new"

# ---------- 6) 结果 ----------
Section '6) 注册结果'
foreach ($p in @("HKLM:\SOFTWARE\Microsoft\CTF\TIP\$CLSID\LanguageProfile\0x00000804\$PROF",
                 "HKCU:\Software\Microsoft\CTF\TIP\$CLSID\LanguageProfile\0x00000804\$PROF")) {
  if (Test-Path $p) {
    $k = Get-Item $p
    Log "  $p"
    $k.GetValueNames() | ForEach-Object { Log ("     {0} = {1}" -f $_, $k.GetValue($_)) }
  } else { Log "  [缺失] $p" }
}
Log ("  InprocServer32 = {0}" -f (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\CLSID\$CLSID\InprocServer32" -EA SilentlyContinue).'(default)')
$cats = Get-ChildItem "HKLM:\SOFTWARE\Microsoft\CTF\TIP\$CLSID\Category\Category" -EA SilentlyContinue
Log ("  已注册类别数 = {0}" -f ($cats | Measure-Object).Count)
Log ("  [x86] WOW6432Node InprocServer32 = {0}" -f (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\WOW6432Node\CLSID\$CLSID\InprocServer32" -EA SilentlyContinue).'(default)')
$cats32 = Get-ChildItem "HKLM:\SOFTWARE\WOW6432Node\Microsoft\CTF\TIP\$CLSID\Category\Category" -EA SilentlyContinue
Log ("  [x86] 已注册类别数 = {0}" -f ($cats32 | Measure-Object).Count)
Log ''
Log "回滚：$bk 下的 .reg 文件逐个 reg import 即可"
