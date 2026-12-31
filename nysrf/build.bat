@echo off
rem nysrf build script: builds x64 (full) + x86 (TSF TIP only)
rem
rem Why x86: 32-bit apps only read HKLM\SOFTWARE\WOW6432Node\...\CTF\TIP and need a
rem 32-bit InprocServer32. Without it they list a dead "nysrf" entry that never loads.
rem
rem About file locks: once nysrf.dll is loaded as an IME by a running app (notepad,
rem browser, editor...), the file is locked and the linker cannot overwrite it. So we
rem rename the old DLL first to free the file name (Windows allows renaming a loaded
rem DLL), then clean up leftover copies that are no longer locked.
rem
rem NOTE: keep this file ASCII-only. cmd.exe reads .bat in the OEM codepage, so
rem non-ASCII bytes in comments corrupt the batch syntax.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSFILE=%TEMP%\nysrf_vs.txt"
"%VSWHERE%" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%VSFILE%"
set "VS="
set /p VS=<"%VSFILE%"
if not defined VS (
  echo [ERROR] Visual Studio / BuildTools not found
  exit /b 1
)
echo Toolchain: %VS%
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 -no_logo >nul
if errorlevel 1 exit /b 1

echo.
echo === x64 : full (TIP + server + test tools + IMM32 x64) ===
if not exist build mkdir build
if exist build\Release\nysrf.dll move /y build\Release\nysrf.dll "build\Release\nysrf.loaded-%RANDOM%.dll" >nul 2>&1
if exist build\Release\nysrf_server.exe move /y build\Release\nysrf_server.exe "build\Release\nysrf_server.loaded-%RANDOM%.exe" >nul 2>&1
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1

echo.
echo === x86 : TSF TIP + IMM32 x86 ===
if not exist build32 mkdir build32
if exist build32\Release\nysrf.dll move /y build32\Release\nysrf.dll "build32\Release\nysrf.loaded-%RANDOM%.dll" >nul 2>&1
cmake -S . -B build32 -G "Visual Studio 17 2022" -A Win32 || exit /b 1
cmake --build build32 --config Release --target ime ime_arch || exit /b 1

rem drop leftover renamed copies that are no longer locked (locked ones stay, harmless)
del /q build\Release\nysrf.loaded-*.dll >nul 2>&1
del /q build\Release\nysrf_server.loaded-*.exe >nul 2>&1
del /q build32\Release\nysrf.loaded-*.dll >nul 2>&1
rem obsolete: the IMM32 artifacts used to be called nysrf.ime in both trees, which made the
rem result depend on link order. They are now nysrf64.ime / nysrf32.ime; drop any stale copy
rem so nobody deploys the wrong file.
del /q build\Release\nysrf.ime >nul 2>&1
del /q build32\Release\nysrf.ime >nul 2>&1

echo.
echo Build OK:
echo   x64 TSF   : build\Release\nysrf.dll + nysrf_server.exe
echo   x86 TSF   : build32\Release\nysrf.dll
echo   IMM32 x64 : build\Release\nysrf64.ime   -^> C:\Windows\System32\nysrf.ime
echo   IMM32 x86 : build32\Release\nysrf32.ime -^> C:\Windows\SysWOW64\nysrf.ime
echo.
echo Register the x86 TSF half with:
echo   C:\Windows\SysWOW64\regsvr32.exe build32\Release\nysrf.dll
echo (see tools\reset-ctf-registration.ps1)
echo Deploy the IMM32 channel with:
echo   powershell -File tools\register-ime64.ps1   (needs one UAC prompt)
