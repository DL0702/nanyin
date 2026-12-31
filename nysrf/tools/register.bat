@echo off
rem Register nysrf IME. Must run as Administrator.
net session >nul 2>&1
if errorlevel 1 (
  echo [ERROR] Right-click this file and "Run as administrator"
  pause
  exit /b 1
)
set "ROOT=%~dp0.."
regsvr32 /s "%ROOT%\build\Release\nysrf.dll"
if errorlevel 1 (
  echo [ERROR] regsvr32 failed
  pause
  exit /b 1
)
echo nysrf.dll registered
tasklist /FI "IMAGENAME eq nysrf_server.exe" 2>nul | find /I "nysrf_server" >nul
if errorlevel 1 start "" "%ROOT%\build\Release\nysrf_server.exe"
echo nysrf_server started
echo Now press Win+Space and pick "nysrf pinyin"
pause
