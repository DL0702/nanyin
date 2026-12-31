@echo off
rem Unregister nysrf IME. Must run as Administrator.
net session >nul 2>&1
if errorlevel 1 (
  echo [ERROR] Right-click this file and "Run as administrator"
  pause
  exit /b 1
)
taskkill /IM nysrf_server.exe /F >nul 2>&1
reg delete "HKCU\Control Panel\International\User Profile\zh-Hans-CN" /v "0804:{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}" /f >nul 2>&1
regsvr32 /s /u "%~dp0..\build\Release\nysrf.dll"
echo nysrf unregistered
pause
