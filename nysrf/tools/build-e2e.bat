@echo off
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSFILE=%TEMP%\nysrf_vs2.txt"
"%VSWHERE%" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%VSFILE%"
set "VS="
set /p VS=<"%VSFILE%"
if not defined VS (
  echo [ERROR] VS not found
  exit /b 1
)
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 -no_logo >nul
cd /d G:\nysrf
msbuild build\e2e_tsf.vcxproj /p:Configuration=Release /p:Platform=x64 /v:m /nologo
exit /b %ERRORLEVEL%
