$ErrorActionPreference = 'Stop'
$out = 'G:\nysrf-fix-backup\fix-wow64.log'
"start" | Out-File $out -Encoding UTF8

$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'

# 64 位：指向 System32 的版本化 DLL
$p64 = 'C:\Windows\System32\nysrf_2_1_75.dll'
# 32 位：指向 SysWOW64 的版本化 DLL（注意路径大小写要写成 SysWOW64，部署脚本里写的是 SysWOW64）
$p32 = 'C:\Windows\SysWOW64\nysrf_2_1_75.dll'

foreach ($p in @($p64, $p32)) {
    if (-not (Test-Path -LiteralPath $p)) {
        "MISSING: $p" | Out-File $out -Append -Encoding UTF8
        exit 1
    }
    $sig = (Get-AuthenticodeSignature $p).Status
    "found $p sig=$sig" | Out-File $out -Append -Encoding UTF8
}

# 64 位视图
$k64 = "HKLM:\Software\Classes\CLSID\$clsid\InprocServer32"
Set-ItemProperty -Path $k64 -Name '(default)' -Value $p64 -ErrorAction Stop
"64-bit: " + (Get-ItemProperty $k64 -Name '(default)').'(default)' | Out-File $out -Append -Encoding UTF8

# 32 位视图（关键！WPS 是 32 位进程，只看这个）
$k32 = "HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$clsid\InprocServer32"
Set-ItemProperty -Path $k32 -Name '(default)' -Value $p32 -ErrorAction Stop
"32-bit: " + (Get-ItemProperty $k32 -Name '(default)').'(default)' | Out-File $out -Append -Encoding UTF8

# 顺带把旧的固定名文件也刷成当前构建（保险，避免别的 32 位程序仍按旧路径加载）
$cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object { $_.Subject -match 'nysrf Dev Code Signing' } | Select-Object -First 1
foreach ($pair in @(@('G:\nysrf\build\Release\nysrf.dll', 'C:\Windows\System32\nysrf.dll'),
                    @('G:\nysrf\build32\Release\nysrf.dll', 'C:\Windows\SysWOW64\nysrf.dll'))) {
    $src = $pair[0]; $dst = $pair[1]
    if (Test-Path $src) {
        $bak = $dst + '.bak-' + (Get-Date -Format 'yyyyMMddHHmmss')
        if (Test-Path $dst) { Move-Item $dst $bak -Force -ErrorAction SilentlyContinue }
        Copy-Item $src $dst -Force -ErrorAction SilentlyContinue
        if (Test-Path $dst) {
            if ($cert) { $null = Set-AuthenticodeSignature -FilePath $dst -Certificate $cert -HashAlgorithm SHA256 -ErrorAction SilentlyContinue }
            "refreshed $dst sig=" + (Get-AuthenticodeSignature $dst).Status | Out-File $out -Append -Encoding UTF8
        } else {
            "could not refresh $dst（被占用，跳过）" | Out-File $out -Append -Encoding UTF8
        }
    }
}

"done" | Out-File $out -Append -Encoding UTF8
