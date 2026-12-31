@echo off
rem nysrf 自解压安装包入口：IExpress 的 AppLaunched 不支持传参数，所以套一层 cmd。
rem 实际工作都在 install.ps1 里（它会自己请求提权）。
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1"
