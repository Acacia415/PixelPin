; Compatibility with in-place upgrades. Only retire entries belonging to this installation.
!define PREVIOUS_NAME "PixelPin"
!define PREVIOUS_UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\${PREVIOUS_NAME}"
Var PreviousExe
Var PreviousLocation
Var FailureMarker

!include "StrFunc.nsh"
${StrRep}

Function FindPreviousInstallation
  ${If} $PortableTestMode == "1"
    Return
  ${EndIf}
  ReadRegStr $PreviousLocation HKCU "${PREVIOUS_UNINST}" "InstallLocation"
  ${If} $UpdatePid > 0
  ${OrIf} $PreviousLocation == ""
  ${OrIf} $INSTDIR != "$LOCALAPPDATA\Programs\${APP_NAME}"
  ${OrIf} ${FileExists} "$INSTDIR\${APP_EXE}"
    Return
  ${EndIf}
  ; NSIS removes /D from $CMDLINE before calling .onInit.
  System::Call 'kernel32::GetCommandLineW() w .r0'
  ClearErrors
  ${GetOptions} $0 "/D=" $1
  ${If} ${Errors}
  ${AndIf} ${FileExists} "$PreviousLocation\${PREVIOUS_NAME}.exe"
    StrCpy $INSTDIR "$PreviousLocation"
  ${EndIf}
  ClearErrors
FunctionEnd

Function DetectInstalledExecutable
  StrCpy $PreviousExe "${APP_EXE}"
  StrCpy $FailureMarker ".swooframe-update-failed"
  ${IfNot} ${FileExists} "$INSTDIR\${APP_EXE}"
  ${AndIf} ${FileExists} "$INSTDIR\${PREVIOUS_NAME}.exe"
    StrCpy $PreviousExe "${PREVIOUS_NAME}.exe"
    StrCpy $FailureMarker ".pixelpin-update-failed"
  ${EndIf}
FunctionEnd

!macro MoveShellEntry key
  ReadRegStr $0 HKCU "Software\Classes\${key}\shell\${PREVIOUS_NAME}\command" ""
  ${StrRep} $0 $0 "/" "\"
  ${If} $0 == '"$INSTDIR\$PreviousExe" --pin-file "%1"'
    ClearErrors
    WriteRegStr HKCU "Software\Classes\${key}\shell\${APP_NAME}" "" "使用衔帧 ${APP_NAME} 贴图"
    WriteRegStr HKCU "Software\Classes\${key}\shell\${APP_NAME}" "Icon" '"$INSTDIR\${APP_EXE}",0'
    WriteRegStr HKCU "Software\Classes\${key}\shell\${APP_NAME}\command" "" '"$INSTDIR\${APP_EXE}" --pin-file "%1"'
    ${IfNot} ${Errors}
      DeleteRegKey HKCU "Software\Classes\${key}\shell\${PREVIOUS_NAME}"
    ${EndIf}
  ${EndIf}
!macroend

Function CommitPreviousInstallation
  ${If} $PreviousExe != "${PREVIOUS_NAME}.exe"
  ${OrIf} $PreviousLocation != $INSTDIR
  ${OrIf} $PortableTestMode == "1"
    Return
  ${EndIf}
  ReadRegStr $0 HKCU "${RUN_KEY}" "${PREVIOUS_NAME}"
  ${StrRep} $0 $0 "/" "\"
  ${If} $0 == '"$INSTDIR\$PreviousExe" --tray'
    ClearErrors
    WriteRegStr HKCU "${RUN_KEY}" "${APP_NAME}" '"$INSTDIR\${APP_EXE}" --tray'
    ${IfNot} ${Errors}
      DeleteRegValue HKCU "${RUN_KEY}" "${PREVIOUS_NAME}"
    ${EndIf}
  ${EndIf}
  !insertmacro MoveShellEntry "*"
  !insertmacro MoveShellEntry "SystemFileAssociations\.jpg"
  !insertmacro MoveShellEntry "SystemFileAssociations\.jpeg"
  !insertmacro MoveShellEntry "SystemFileAssociations\.png"
  !insertmacro MoveShellEntry "SystemFileAssociations\.gif"
  !insertmacro MoveShellEntry "SystemFileAssociations\.bmp"
  !insertmacro MoveShellEntry "SystemFileAssociations\.webp"
  !insertmacro MoveShellEntry "SystemFileAssociations\.ico"
  !insertmacro MoveShellEntry "SystemFileAssociations\.tiff"
  !insertmacro MoveShellEntry "SystemFileAssociations\.tif"
  !insertmacro MoveShellEntry "SystemFileAssociations\.apng"
  ${If} ${FileExists} "$DESKTOP\${PREVIOUS_NAME}.lnk"
    ${If} $UpdatePid > 0
      CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "--tray" "$INSTDIR\${APP_EXE}" 0
    ${EndIf}
    Delete "$DESKTOP\${PREVIOUS_NAME}.lnk"
  ${EndIf}
  Delete "$SMPROGRAMS\${PREVIOUS_NAME}\${PREVIOUS_NAME}.lnk"
  Delete "$SMPROGRAMS\${PREVIOUS_NAME}\卸载 ${PREVIOUS_NAME}.lnk"
  RMDir "$SMPROGRAMS\${PREVIOUS_NAME}"
  DeleteRegKey HKCU "${PREVIOUS_UNINST}"
  ClearErrors
FunctionEnd
