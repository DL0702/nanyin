# 版本化部署：把 DLL 装成 nysrf_<版本>.dll 并更新 TIP 注册
#
# 为什么这样做（用户 2026-11-28 提问：为啥不能自己重新加载新 DLL，搜狗是怎么做的？）
#   Windows 的模块加载是按**路径**缓存的。进程一旦加载了 C:\Windows\System32\nysrf.dll，
#   你再覆盖这个文件，已运行的进程仍然用内存里的旧代码 —— 这是 loader 的行为，
#   不是代码能控制的。所以固定文件名的部署方式，永远需要重启宿主程序才生效。
#   搜狗的做法是**版本化路径**（C:\Program Files\SogouInput\13.7.0.6806\SogouTSF.dll），
#   升级后注册表指向新路径，于是：
#     · 新启动的进程  -> 按新路径加载 -> 拿到新版
#     · 已运行的进程  -> 继续用旧文件   -> 不受影响
#   我们照做：DLL 装成 nysrf_<版本>.dll，改 HKLM\Software\Classes\CLSID\{...}\InprocServer32。
#
# 用法（需要管理员）：
#   powershell -ExecutionPolicy Bypass -File tools\deploy-versioned.ps1 -Version 2.1.72

param(
    [Parameter(Mandatory = $true)][string]$Version,
    [switch]$NoSign
)

$ErrorActionPreference = 'Stop'

$CLSID = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$src64 = 'G:\nysrf\build\Release\nysrf.dll'
$src32 = 'G:\nysrf\build32\Release\nysrf.dll'
$dirSys = 'C:\Windows\System32'
$dirWow = 'C:\Windows\SysWOW64'

$name = "nysrf_$($Version.Replace('.', '_')).dll"
$dst64 = Join-Path $dirSys $name
$dst32 = Join-Path $dirWow $name

function Log($m) { Write-Host "[deploy] $m" }

Log "version = $Version"
Log "target name = $name"

# ① 签名（部署前签，签完再拷，避免 md5 对比误判）
if (-not $NoSign) {
    $cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
            Where-Object { $_.Subject -match 'nysrf Dev Code Signing' } | Select-Object -First 1
    if ($cert) {
        foreach ($f in @($src64, $src32)) {
            if (Test-Path $f) {
                $null = Set-AuthenticodeSignature -FilePath $f -Certificate $cert -HashAlgorithm SHA256 -EA SilentlyContinue
                Log "signed $(Split-Path $f -Leaf)"
            }
        }
    } else {
        Log "警告: 找不到签名证书，跳过签名"
    }
}

# ② 拷贝成版本化文件名
foreach ($pair in @(@($src64, $dst64), @($src32, $dst32))) {
    $s = $pair[0]; $d = $pair[1]
    if (-not (Test-Path $s)) { Log "跳过（源不存在）: $s"; continue }
    if (Test-Path $d) {
        Log "已存在同版本文件，覆盖: $d"
    }
    Copy-Item $s $d -Force
    Log "installed $d"
}

# ③ 更新 TIP 注册（新进程会读这个路径）
$key = "HKLM:\Software\Classes\CLSID\$CLSID\InprocServer32"
if (-not (Test-Path $key)) {
    Log "错误: 注册表键不存在 $key —— 请先跑一次安装程序"
    exit 1
}
$old = (Get-ItemProperty $key -Name '(default)' -EA SilentlyContinue).'(default)'
Set-ItemProperty -Path $key -Name '(default)' -Value $dst64
Log "InprocServer32 (64-bit): $old -> $dst64"

# ③b 【32 位视图 —— 必须写】
# 这是 2026-12-07 找到的根因：这个脚本以前只写 64 位视图，于是所有 32 位程序
# （WPS、润工作 Rwork3.0 等一批国产软件都是 32 位）继续从
#   HKLM\SOFTWARE\WOW6432Node\Classes\CLSID\{...}\InprocServer32
# 读旧路径，加载 SysWOW64 里那份老 DLL —— 表现为「字母翻倍、突然无法录入」。
# 32 位进程**只看** WOW6432Node，64 位进程只看 Classes，两个都必须指向当前版本。
$key32 = "HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$CLSID\InprocServer32"
if (Test-Path $key32) {
    $old32 = (Get-ItemProperty $key32 -Name '(default)' -EA SilentlyContinue).'(default)'
    try {
        Set-ItemProperty -Path $key32 -Name '(default)' -Value $dst32 -ErrorAction Stop
        $now32 = (Get-ItemProperty $key32 -Name '(default)' -ErrorAction Stop).'(default)'
        if ($now32 -ne $dst32) { throw ("写回的值不对: " + $now32) }
        Log "InprocServer32 (32-bit): $old32 -> $now32"
    } catch {
        # 这里**不能**静默跳过：32 位视图没改，WPS 一定还在用旧 DLL
        Log ("错误: 32 位视图写入失败 - " + $_.Exception.Message)
        exit 1
    }
} else {
    Log "错误: 32 位注册表键不存在 $key32 —— 32 位程序（WPS 等）将无法使用输入法"
    exit 1
}

# ④ 列出 System32 下所有 nysrf_*.dll，提示哪些可以以后清理
#    注意：不能立刻删旧的 —— 还在运行的进程占着它们
$olds = Get-ChildItem $dirSys -Filter 'nysrf_*.dll' -EA SilentlyContinue |
        Where-Object { $_.Name -ne $name } |
        Select-Object Name, @{n = 'MB'; e = { [math]::Round($_.Length / 1MB, 2) } }, LastWriteTime
if ($olds) {
    Log "保留的旧版本（等使用它们的进程退出后可清理）："
    $olds | ForEach-Object { Log ("  {0}  {1}MB  {2}" -f $_.Name, $_.MB, $_.LastWriteTime) }
}

Log "完成。新启动的程序会加载 $name；已运行的程序仍用各自的旧版本。"
Log "（引擎 nysrf_server.exe 不需要版本化，它在 D:\\nysrf，重启一次即可。）"
