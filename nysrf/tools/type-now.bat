@echo off
set WPSWORD=dianzi
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "G:\nysrf\tools\type-wps.ps1" > "C:\ProgramData\nysrf\type-out.txt" 2>&1
