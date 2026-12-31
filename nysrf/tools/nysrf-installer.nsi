; nysrf 拼音输入法 安装程序（NSIS / MUI2）
;
; 界面参考 G:\notepad_dl\release 的安装器（electron-builder NSIS）：
;   已安装时先显示「选择操作」页：升级 / 卸载
;   然后「选定安装位置」→「正在安装」→「正在完成」（带运行勾选）
;
; 安装/卸载的实际工作仍由 install.ps1 / uninstall.ps1 完成（TSF 注册、版本化 DLL、
; 引擎守护、词库部署等都在里面）。这里只负责向导界面和进度。
;
; 编译（makensis 来自 electron-builder 缓存里的 NSIS 3.0.4.1）：
;   makensis.exe /DSTAGE=<stage目录> /DOUTFILE=<输出 exe> tools\nysrf-installer.nsi

Unicode true

!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef STAGE
  !define STAGE "G:\nysrf\dist\nysrf-stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "G:\nysrf\dist\nysrf-setup.exe"
!endif
!ifndef APPLNAME
  !define APPLNAME "nysrf 拼音输入法"
!endif
!ifndef REQLEVEL
  !define REQLEVEL admin
!endif
!ifndef ROOT
  !define ROOT "G:\nysrf"
!endif

Name "${APPLNAME}"
Caption "${APPLNAME} 安装"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\nysrf"
InstallDirRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\nysrf" "InstallLocation"
RequestExecutionLevel ${REQLEVEL}
BrandingText "nysrf"
ShowInstDetails nevershow

!define MUI_ICON "${ROOT}\assets\icons\nysrf.ico"
!define MUI_UNICON "${ROOT}\assets\icons\nysrf.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${ROOT}\tools\installer-sidebar.bmp"
!define MUI_ABORTWARNING

; 完成页：勾选「运行 nysrf 拼音输入法」→ 打开设置窗（--settings）
!define MUI_FINISHPAGE_RUN "$INSTDIR\nysrf_server.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS "--settings"
!define MUI_FINISHPAGE_RUN_TEXT "运行 ${APPLNAME}(&R)"

Var OldUninstExe
Var OldUninstDir
Var OldVersion
Var RadioUpgrade
Var RadioUninstall
Var Dlg

Function .onInit
  ; NSIS 是 32 位进程：不设 SetRegView 64 的话读不到 64 位 Uninstall\nysrf
  SetRegView 64
  ReadRegStr $OldUninstExe HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\nysrf" "UninstallString"
  ReadRegStr $OldUninstDir HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\nysrf" "InstallLocation"
  ReadRegStr $OldVersion   HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\nysrf" "DisplayVersion"

  ; 注册表里可能带引号：剥掉
  ${If} $OldUninstExe != ""
    StrCpy $0 $OldUninstExe 1
    ${If} $0 == "$\""
      StrCpy $OldUninstExe $OldUninstExe "" 1
      StrLen $0 $OldUninstExe
      IntOp $0 $0 - 1
      StrCpy $OldUninstExe $OldUninstExe $0
    ${EndIf}
  ${EndIf}
  ${If} $OldUninstDir != ""
    StrCpy $0 $OldUninstDir 1
    ${If} $0 == "$\""
      StrCpy $OldUninstDir $OldUninstDir "" 1
      StrLen $0 $OldUninstDir
      IntOp $0 $0 - 1
      StrCpy $OldUninstDir $OldUninstDir $0
    ${EndIf}
  ${EndIf}

  ${If} $OldUninstDir == ""
  ${AndIf} $OldUninstExe != ""
    ${GetParent} $OldUninstExe $OldUninstDir
  ${EndIf}

  ${If} $OldUninstDir != ""
    StrCpy $INSTDIR $OldUninstDir
  ${EndIf}
FunctionEnd

; ---------- 「选择操作」页（仅在已安装时显示） ----------
Function UpgradePageCreate
  ${If} $OldUninstExe == ""
    Abort ; 全新安装：跳过本页
  ${EndIf}

  nsDialogs::Create 1018
  Pop $Dlg
  ${If} $Dlg == error
    Abort
  ${EndIf}

  ; 改本页标题/副标题（与 Notepad DL 的注入方式相同）
  FindWindow $1 "#32770" "" $HWNDPARENT
  GetDlgItem $1 $HWNDPARENT 1037
  SendMessage $1 ${WM_SETTEXT} 0 "STR:选择操作"
  GetDlgItem $1 $HWNDPARENT 1038
  SendMessage $1 ${WM_SETTEXT} 0 "STR:检测到已安装的 ${APPLNAME}，请选择升级或卸载"

  ${If} $OldVersion == ""
    StrCpy $OldVersion "旧版本"
  ${EndIf}

  ${NSD_CreateLabel} 0u 6u 100% 22u "检测到已安装 ${APPLNAME} $OldVersion（$OldUninstDir），请选择操作："
  Pop $0

  ${NSD_CreateRadioButton} 10u 34u 90% 14u "升级：覆盖安装新版本，保留现有配置"
  Pop $RadioUpgrade
  ${NSD_CreateRadioButton} 10u 58u 90% 14u "卸载：移除现有安装，并退出本向导"
  Pop $RadioUninstall

  SendMessage $RadioUpgrade ${BM_SETCHECK} ${BST_CHECKED} 0
  nsDialogs::Show
FunctionEnd

Function UpgradePageLeave
  ${If} $OldUninstExe != ""
    SendMessage $RadioUninstall ${BM_GETCHECK} 0 0 $0
    ${If} $0 = ${BST_CHECKED}
      ; 用户选择卸载：运行旧卸载器并等它结束，然后退出本向导
      ExecWait '"$OldUninstExe"'
      Quit
    ${EndIf}
  ${EndIf}
FunctionEnd

; ---------- 向导页面 ----------
Page custom UpgradePageCreate UpgradePageLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_LANGUAGE "SimpChinese"

; ---------- 安装 ----------
Section "Install"
  InitPluginsDir

  ; 把整套安装资源（install.ps1 + payload\*）解到临时目录
  SetOutPath "$PLUGINSDIR\pkg"
  File /r "${STAGE}\*.*"

  ; 失败时不弹「按回车关闭」（无人值守的隐藏 PowerShell）
  System::Call 'kernel32::SetEnvironmentVariable(t "NYSRF_NO_PAUSE", t "1")i'

  SetOutPath "$INSTDIR"
  DetailPrint "正在安装 ${APPLNAME} ..."
  Sleep 60

  ; NSIS 是 32 位进程：直接用 $SYSDIR 会被 WOW64 重定向到 32 位 PowerShell，
  ; 那样 install.ps1 里写 HKLM\Software\Classes 等会全部落到 WOW6432Node。
  ; Sysnative 是 32 位进程专用的真实 System32 别名 -> 启动 64 位 PowerShell。
  nsExec::ExecToLog '"$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "$PLUGINSDIR\pkg\install.ps1" -InstallDir "$INSTDIR"'
  Pop $0

  ${If} $0 != 0
    MessageBox MB_ICONSTOP|MB_OK "安装失败（退出码 $0）。$\r$\n详细日志：$TEMP\nysrf-install.log"
    Abort
  ${EndIf}
SectionEnd
