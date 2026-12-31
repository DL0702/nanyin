# 旧的 IExpress 打包（保留为 .iexpress.bak 备份）。
# 改用自解压 stub：tools/make-setup.ps1（原因：本机 WEXTRACT 报"不支持此系统的簇大小"）
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\make-setup.ps1') @args
