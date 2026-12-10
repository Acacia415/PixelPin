; PixelPin-Native Atomic Update Transaction & Startup Health Rollback (NSIS 3 x64)
; Retires only managed native binaries (PixelPin.exe + runtime_libs/), keeping user data/settings.json untouched.

Var UpdateBackup
Var UpdatePrepared

Function VerifyStagedSha256
  ; Optional pre-install integrity check when /EXPECTED_SHA256=<64-hex> and /PACKAGE_PATH=<file> are supplied
  ClearErrors
  ${GetOptions} $R0 "/EXPECTED_SHA256=" $R8
  ${If} ${Errors}
  ${OrIf} $R8 == ""
    Return
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/PACKAGE_PATH=" $R9
  ${If} ${Errors}
  ${OrIf} $R9 == ""
    Return
  ${EndIf}
  nsExec::ExecToStack 'powershell.exe -NoProfile -NonInteractive -Command "$$h = (Get-FileHash -LiteralPath ''$R9'' -Algorithm SHA256).Hash.ToLowerInvariant(); if ($$h -eq ''$R8''.ToLowerInvariant()) { exit 0 } else { exit 5 }"'
  Pop $0
  Pop $1
  ${If} $0 != 0
    SetErrorLevel 5
    Abort
  ${EndIf}
FunctionEnd

Function PrepareAppUpdate
  StrCpy $UpdateBackup "$INSTDIR\.pixelpin-update"
  ; Reserve the backup directory exclusively; preserve any unfinished prior rollback state.
  System::Call 'kernel32::CreateDirectoryW(w "$UpdateBackup", p 0) i .r0'
  ${If} $0 == 0
    SetErrorLevel 2
    Abort
  ${EndIf}

  CreateDirectory "$UpdateBackup\runtime_snapshot"
  ClearErrors
  Rename "$INSTDIR\${APP_EXE}" "$UpdateBackup\${APP_EXE}"
  IfErrors update_backup_error

  ; Move native Qt6 / LLVM-MinGW runtime DLLs and plugin subdirectories into backup
  IfFileExists "$INSTDIR\platforms\*.*" 0 +2
    Rename "$INSTDIR\platforms" "$UpdateBackup\runtime_snapshot\platforms"
  IfFileExists "$INSTDIR\imageformats\*.*" 0 +2
    Rename "$INSTDIR\imageformats" "$UpdateBackup\runtime_snapshot\imageformats"
  IfFileExists "$INSTDIR\iconengines\*.*" 0 +2
    Rename "$INSTDIR\iconengines" "$UpdateBackup\runtime_snapshot\iconengines"
  IfFileExists "$INSTDIR\styles\*.*" 0 +2
    Rename "$INSTDIR\styles" "$UpdateBackup\runtime_snapshot\styles"
  IfFileExists "$INSTDIR\printsupport\*.*" 0 +2
    Rename "$INSTDIR\printsupport" "$UpdateBackup\runtime_snapshot\printsupport"
  IfFileExists "$INSTDIR\sqldrivers\*.*" 0 +2
    Rename "$INSTDIR\sqldrivers" "$UpdateBackup\runtime_snapshot\sqldrivers"
  IfFileExists "$INSTDIR\tls\*.*" 0 +2
    Rename "$INSTDIR\tls" "$UpdateBackup\runtime_snapshot\tls"
  IfFileExists "$INSTDIR\models\*.*" 0 +2
    Rename "$INSTDIR\models" "$UpdateBackup\runtime_snapshot\models"

  FindFirst $0 $1 "$INSTDIR\*.dll"
  move_dll_loop:
    StrCmp $1 "" move_dll_done
    Rename "$INSTDIR\$1" "$UpdateBackup\runtime_snapshot\$1"
    FindNext $0 $1
    Goto move_dll_loop
  move_dll_done:
  FindClose $0

  StrCpy $UpdatePrepared 1
  Return

  update_backup_error:
    RMDir /r "$UpdateBackup"
    SetErrorLevel 2
    Abort
FunctionEnd

Function RestoreAppUpdate
  ${If} $UpdatePrepared != 1
    Return
  ${EndIf}
  StrCpy $UpdatePrepared 0

  ; Retire newly unpacked executable & runtime DLLs without touching user data/ or portable.flag
  SetOutPath "$INSTDIR"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\*.dll"
  RMDir /r "$INSTDIR\platforms"
  RMDir /r "$INSTDIR\imageformats"
  RMDir /r "$INSTDIR\iconengines"
  RMDir /r "$INSTDIR\styles"
  RMDir /r "$INSTDIR\printsupport"
  RMDir /r "$INSTDIR\sqldrivers"
  RMDir /r "$INSTDIR\tls"
  RMDir /r "$INSTDIR\models"

  ClearErrors
  IfFileExists "$UpdateBackup\runtime_snapshot\platforms\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\platforms" "$INSTDIR\platforms"
  IfFileExists "$UpdateBackup\runtime_snapshot\imageformats\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\imageformats" "$INSTDIR\imageformats"
  IfFileExists "$UpdateBackup\runtime_snapshot\iconengines\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\iconengines" "$INSTDIR\iconengines"
  IfFileExists "$UpdateBackup\runtime_snapshot\styles\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\styles" "$INSTDIR\styles"
  IfFileExists "$UpdateBackup\runtime_snapshot\printsupport\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\printsupport" "$INSTDIR\printsupport"
  IfFileExists "$UpdateBackup\runtime_snapshot\sqldrivers\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\sqldrivers" "$INSTDIR\sqldrivers"
  IfFileExists "$UpdateBackup\runtime_snapshot\tls\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\tls" "$INSTDIR\tls"
  IfFileExists "$UpdateBackup\runtime_snapshot\models\*.*" 0 +2
    Rename "$UpdateBackup\runtime_snapshot\models" "$INSTDIR\models"

  FindFirst $0 $1 "$UpdateBackup\runtime_snapshot\*.dll"
  restore_dll_loop:
    StrCmp $1 "" restore_dll_done
    Rename "$UpdateBackup\runtime_snapshot\$1" "$INSTDIR\$1"
    FindNext $0 $1
    Goto restore_dll_loop
  restore_dll_done:
  FindClose $0

  Rename "$UpdateBackup\${APP_EXE}" "$INSTDIR\${APP_EXE}"
  IfErrors update_restore_error

  RMDir /r "$UpdateBackup"
  FileOpen $0 "$INSTDIR\.pixelpin-update-failed" w
  ${IfNot} ${Errors}
    FileWrite $0 "${APP_VERSION}"
    FileClose $0
  ${EndIf}
  ${If} $PortableTestMode == "0"
    Exec '"$INSTDIR\${APP_EXE}" --tray'
  ${EndIf}
  SetErrorLevel 3
  Return

  update_restore_error:
    SetErrorLevel 4
FunctionEnd

Function CheckUpdatedStartup
  ; NSIS runs as a 32-bit process: STARTUPINFOW = 68 bytes, PROCESS_INFORMATION = 16 bytes
  System::Call 'kernel32::GlobalAlloc(i 0x40, i 68) p .r0'
  System::Call 'kernel32::GlobalAlloc(i 0x40, i 16) p .r1'
  StrCpy $2 0
  ${If} $0 != 0
  ${AndIf} $1 != 0
    System::Call '*$0(i 68)'
    StrCpy $7 '$\"$INSTDIR\${APP_EXE}$\" --tray --update-health'
    System::Call 'kernel32::CreateProcessW(w "$INSTDIR\${APP_EXE}", w r7, p 0, p 0, i 0, i 4, p 0, w "$INSTDIR", p r0, p r1) i .r2'
  ${EndIf}
  ${If} $2 != 0
    System::Call '*$1(p .r3, p .r4, i, i)'
  ${EndIf}
  System::Call 'kernel32::GlobalFree(p r0) p'
  System::Call 'kernel32::GlobalFree(p r1) p'
  ${If} $2 == 0
    Return
  ${EndIf}

  StrCpy $2 0
  System::Call 'kernel32::CreateJobObjectW(p 0, p 0) p .r5'
  ${If} $5 != 0
    System::Call 'kernel32::AssignProcessToJobObject(p r5, p r3) i .r2'
  ${EndIf}
  ${If} $2 == 0
    System::Call 'kernel32::TerminateProcess(p r3, i 1)'
    Goto update_process_failed
  ${EndIf}

  StrCpy $2 0
  System::Call 'kernel32::ResumeThread(p r4) i .r6'
  ${If} $6 == -1
    Goto update_terminate_job
  ${EndIf}

  StrCpy $7 120
  update_wait_ready:
    System::Call 'kernel32::WaitForSingleObject(p r3, i 500) i .r6'
    ${If} $6 != 258
      Goto update_terminate_job
    ${EndIf}
    ClearErrors
    FileOpen $8 "$UpdateBackup\healthy" r
    ${IfNot} ${Errors}
      FileRead $8 $9
      FileClose $8
      ${If} $9 == "${APP_VERSION}"
        StrCpy $2 1
        Goto update_close_handles
      ${EndIf}
    ${EndIf}
    IntOp $7 $7 - 1
    ${If} $7 > 0
      Goto update_wait_ready
    ${EndIf}

  update_terminate_job:
    System::Call 'kernel32::TerminateJobObject(p r5, i 1)'
  update_process_failed:
    System::Call 'kernel32::WaitForSingleObject(p r3, i 5000) i .r6'
  update_close_handles:
    System::Call 'kernel32::CloseHandle(p r3)'
    System::Call 'kernel32::CloseHandle(p r4)'
    ${If} $5 != 0
      System::Call 'kernel32::CloseHandle(p r5)'
    ${EndIf}
FunctionEnd

Function .onInstFailed
  Call RestoreAppUpdate
FunctionEnd
