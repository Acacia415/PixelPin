; PixelPin Standard Windows x64 Installer Script (NSIS 3 Modern UI 2)
Unicode True
ManifestDPIAware true

!ifndef APP_NAME
  !define APP_NAME "PixelPin"
!endif
!ifndef APP_VERSION
  !define APP_VERSION "1.0.0"
!endif
!ifndef APP_PUBLISHER
  !define APP_PUBLISHER "PixelPin Contributors"
!endif
!ifndef APP_EXE
  !define APP_EXE "PixelPin.exe"
!endif
!ifndef DIST_SOURCE_DIR
  !define DIST_SOURCE_DIR "..\dist\PixelPin"
!endif
!ifndef OUTPUT_INSTALLER
  !define OUTPUT_INSTALLER "..\dist\PixelPin-Setup-${APP_VERSION}-x64.exe"
!endif

!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
!define RUN_KEY "Software\Microsoft\Windows\CurrentVersion\Run"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "${OUTPUT_INSTALLER}"
InstallDir "$LOCALAPPDATA\Programs\${APP_NAME}"
InstallDirRegKey HKCU "${UNINST_KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 64

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"

!define MUI_ABORTWARNING
!define MUI_ICON "..\ui\icons\pixelpin.ico"
!define MUI_UNICON "..\ui\icons\pixelpin.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_PARAMETERS "--tray"
!define MUI_FINISHPAGE_RUN_TEXT "立即启动 ${APP_NAME}（常驻系统托盘与悬浮球）"

; Wizard Pages
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

; Uninstaller Pages
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

; Languages (Simplified Chinese default + English fallback)
!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "English"

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "ProductName" "${APP_NAME}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "FileDescription" "${APP_NAME} Windows 安装程序"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "FileVersion" "${APP_VERSION}.0"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "LegalCopyright" "MIT License"

Var PortableTestMode
Var DetectedAutorun
Var UpdatePid

!include "update_transaction.nsh"

; Check whether $R3 (settings.json path) contains `"run_after_boot": true` or `"run_after_boot":true`.
; Sets $DetectedAutorun = "1" when matched.
Function CheckSettingsFileAutorun
  IfFileExists "$R3" 0 check_done
  ClearErrors
  FileOpen $R4 "$R3" r
  IfErrors check_done
  read_loop:
    FileRead $R4 $R5
    IfErrors close_file
    ; Look for "run_after_boot" on this line first (fast skip for all other ~90 lines)
    StrCpy $R6 '"run_after_boot"'
    Call LineContainsNeedle
    ${If} $R7 == "1"
      StrCpy $R6 'true'
      Call LineContainsNeedle
      ${If} $R7 == "1"
        StrCpy $DetectedAutorun "1"
      ${EndIf}
      Goto close_file
    ${EndIf}
    Goto read_loop
  close_file:
    FileClose $R4
  check_done:
FunctionEnd

; Pure-NSIS substring search: checks if $R5 contains $R6 -> sets $R7 = "1" or "0"
Function LineContainsNeedle
  Push $0
  Push $1
  Push $2
  Push $3
  StrCpy $R7 "0"
  StrLen $2 $R5
  StrLen $3 $R6
  ${If} $3 == 0
    Goto needle_done
  ${EndIf}
  ${If} $2 < $3
    Goto needle_done
  ${EndIf}
  IntOp $2 $2 - $3
  StrCpy $0 0
  needle_loop:
    ${If} $0 > $2
      Goto needle_done
    ${EndIf}
    StrCpy $1 $R5 $3 $0
    ${If} $1 == $R6
      StrCpy $R7 "1"
      Goto needle_done
    ${EndIf}
    IntOp $0 $0 + 1
    Goto needle_loop
  needle_done:
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Section "!${APP_NAME} 主程序 (必选)" SecCore
  SectionIn RO

  ${If} $UpdatePid > 0
    ; Wait for the requesting instance to flush and close its files.
    System::Call 'kernel32::OpenProcess(i 0x00100000, i 0, i $UpdatePid) p .r0 ?e'
    Pop $1
    ${If} $0 != 0
      System::Call 'kernel32::WaitForSingleObject(p r0, i 120000) i .r1'
      System::Call 'kernel32::CloseHandle(p r0)'
      ${If} $1 != 0
        SetErrorLevel 2
        Abort
      ${EndIf}
    ${ElseIf} $1 != 87
      SetErrorLevel 2
      Abort
    ${EndIf}
    Call PrepareAppUpdate
  ${ElseIf} $PortableTestMode == "0"
    nsExec::ExecToStack 'taskkill /F /T /IM "${APP_EXE}"'
    Pop $0
    Pop $1
    Sleep 400
  ${EndIf}

  ClearErrors
  SetOutPath "$INSTDIR"
  File "${DIST_SOURCE_DIR}\${APP_EXE}"
  SetOutPath "$INSTDIR\_internal"
  File /r "${DIST_SOURCE_DIR}\_internal\*.*"
  ${If} $UpdatePrepared == 1
    ${If} ${Errors}
      Call RestoreAppUpdate
      Abort
    ${EndIf}
    SetOutPath "$INSTDIR"
    Call CheckUpdatedStartup
    ${If} $2 != 1
      Call RestoreAppUpdate
      Abort
    ${EndIf}
    StrCpy $UpdatePrepared 0
    RMDir /r "$UpdateBackup"
    Delete "$INSTDIR\.pixelpin-update-failed"
  ${EndIf}

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ${If} $PortableTestMode == "0"
    ; Start Menu Shortcuts
    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "--tray" "$INSTDIR\${APP_EXE}" 0
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\卸载 ${APP_NAME}.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0

    ; Standard Windows Add/Remove Programs Registration
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE},0"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
    WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
    WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" "$\"$INSTDIR\Uninstall.exe$\" /S"
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1

    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
  ${EndIf}
SectionEnd

Section "创建桌面快捷方式" SecDesktop
  ${If} $PortableTestMode == "0"
  ${AndIf} $UpdatePid == 0
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "--tray" "$INSTDIR\${APP_EXE}" 0
  ${EndIf}
SectionEnd

Section /o "开机自动启动" SecAutorun
  ; Actual registry + settings.json synchronization runs in hidden -SyncAutorun below
  ; so both checked (enable) and unchecked (disable on upgrade) states stay 1:1 in sync.
SectionEnd

Section -SyncAutorun
  ${If} $UpdatePid > 0
    Return
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecAutorun}
    ${If} $PortableTestMode == "0"
      WriteRegStr HKCU "${RUN_KEY}" "${APP_NAME}" "$\"$INSTDIR\${APP_EXE}$\" --tray"
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 1'
      Pop $0
      Pop $1
    ${Else}
      FileOpen $R9 "$INSTDIR\portable.flag" w
      FileClose $R9
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 1 --no-registry'
      Pop $0
      Pop $1
    ${EndIf}
  ${Else}
    ${If} $PortableTestMode == "0"
      DeleteRegValue HKCU "${RUN_KEY}" "${APP_NAME}"
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 0'
      Pop $0
      Pop $1
    ${Else}
      FileOpen $R9 "$INSTDIR\portable.flag" w
      FileClose $R9
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 0 --no-registry'
      Pop $0
      Pop $1
    ${EndIf}
  ${EndIf}
SectionEnd

; Defined after Sections so ${SecAutorun} resolves to the exact section index.
Function .onInit
  StrCpy $PortableTestMode "0"
  StrCpy $DetectedAutorun "0"
  ${GetParameters} $R0
  StrCpy $UpdatePid "0"
  StrCpy $UpdatePrepared "0"
  ClearErrors
  ${GetOptions} $R0 "/UPDATE=" $R1
  ${IfNot} ${Errors}
    IntOp $UpdatePid $R1 + 0
  ${EndIf}

  ClearErrors
  ${GetOptions} $R0 "/PORTABLETEST" $R1
  ${IfNot} ${Errors}
    StrCpy $PortableTestMode "1"
  ${EndIf}
  ${If} $UpdatePid > 0
    Return
  ${EndIf}

  ; Explicit CLI override (/AUTORUN=1 or /AUTORUN=0) takes highest precedence
  ClearErrors
  ${GetOptions} $R0 "/AUTORUN=" $R1
  ${IfNot} ${Errors}
    ${If} $R1 == "1"
      !insertmacro SelectSection ${SecAutorun}
    ${Else}
      !insertmacro UnselectSection ${SecAutorun}
    ${EndIf}
    Return
  ${EndIf}

  ; Auto-detect prior auto-start preference on upgrade / reinstall:
  ; 1. Portable data dir inside $INSTDIR (if portable.flag / portable.txt exists)
  ${If} $INSTDIR != ""
    IfFileExists "$INSTDIR\portable.flag" check_portable_cfg 0
    IfFileExists "$INSTDIR\portable.txt" check_portable_cfg check_normal_cfg
    check_portable_cfg:
      StrCpy $R3 "$INSTDIR\data\settings.json"
      Call CheckSettingsFileAutorun
      Goto apply_detected_autorun
  ${EndIf}

  check_normal_cfg:
  ${If} $PortableTestMode == "0"
    ; 2. Existing HKCU\Software\Microsoft\Windows\CurrentVersion\Run\PixelPin
    ReadRegStr $R2 HKCU "${RUN_KEY}" "${APP_NAME}"
    ${If} $R2 != ""
      StrCpy $DetectedAutorun "1"
    ${EndIf}
    ; 3. Existing %LOCALAPPDATA%\PixelPin\data\settings.json ("run_after_boot": true)
    ${If} $DetectedAutorun == "0"
      StrCpy $R3 "$LOCALAPPDATA\${APP_NAME}\data\settings.json"
      Call CheckSettingsFileAutorun
    ${EndIf}
  ${EndIf}

  apply_detected_autorun:
  ${If} $DetectedAutorun == "1"
    !insertmacro SelectSection ${SecAutorun}
  ${EndIf}
FunctionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecCore} "安装 ${APP_NAME} 核心程序、离线 OCR 模型及运行库。"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "在桌面创建 ${APP_NAME} 启动快捷方式。"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAutorun} "登录 Windows 后自动在后台启动 ${APP_NAME}。"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  nsExec::ExecToStack 'taskkill /F /T /IM "${APP_EXE}"'
  Pop $0
  Pop $1

  ; Clean up shortcuts and system integration registry keys
  Delete "$DESKTOP\${APP_NAME}.lnk"
  RMDir /r "$SMPROGRAMS\${APP_NAME}"
  DeleteRegValue HKCU "${RUN_KEY}" "${APP_NAME}"
  DeleteRegKey HKCU "Software\Classes\*\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.jpg\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.jpeg\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.png\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.gif\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.bmp\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.webp\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.ico\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.tiff\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.tif\shell\PixelPin"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.apng\shell\PixelPin"
  DeleteRegKey HKCU "${UNINST_KEY}"

  ; Remove application binaries
  RMDir /r "$INSTDIR\_internal"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
