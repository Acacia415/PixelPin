; Swooframe-Native Atomic Update Transaction & Startup Health Rollback (NSIS 3 x64)
; Retires only managed native binaries (Swooframe.exe + runtime_libs/), keeping user data/settings.json untouched.

Var UpdateBackup
Var UpdatePrepared
Var UpdateExpectedHash
Var UpdatePackagePath
Var UpdateHashResult

Function VerifyStagedSha256
  ; The two arguments form one optional pre-install integrity check.
  StrCpy $UpdateExpectedHash ""
  StrCpy $UpdatePackagePath ""
  ClearErrors
  ${GetOptions} $R0 "/EXPECTED_SHA256=" $UpdateExpectedHash
  ClearErrors
  ${GetOptions} $R0 "/PACKAGE_PATH=" $UpdatePackagePath
  ${If} $UpdateExpectedHash == ""
  ${AndIf} $UpdatePackagePath == ""
    Return
  ${EndIf}
  ${If} $UpdateExpectedHash == ""
  ${OrIf} $UpdatePackagePath == ""
    SetErrorLevel 5
    Abort
  ${EndIf}

  ; Pass the path and digest as data. Quoting them inside PowerShell source breaks paths with apostrophes.
  Push $UpdateExpectedHash
  System::Call 'kernel32::SetEnvironmentVariableW(w "SWOOFRAME_NSIS_EXPECTED_SHA256", w s) i .r0'
  Push $UpdatePackagePath
  System::Call 'kernel32::SetEnvironmentVariableW(w "SWOOFRAME_NSIS_PACKAGE_PATH", w s) i .r1'
  ${If} $0 == 0
  ${OrIf} $1 == 0
    SetErrorLevel 5
    Abort
  ${EndIf}
  ; Use the framework directly so hash verification does not rely on PowerShell module discovery.
  nsExec::ExecToStack '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "try { $$file = [IO.File]::OpenRead($$env:SWOOFRAME_NSIS_PACKAGE_PATH); try { $$sha = [Security.Cryptography.SHA256]::Create(); try { $$actual = [BitConverter]::ToString($$sha.ComputeHash($$file)).Replace([string][char]45,[string]::Empty) } finally { $$sha.Dispose() } } finally { $$file.Dispose() }; if ($$actual -ieq $$env:SWOOFRAME_NSIS_EXPECTED_SHA256) { exit 0 } } catch {}; exit 5"'
  Pop $UpdateHashResult
  Pop $1
  System::Call 'kernel32::SetEnvironmentVariableW(w "SWOOFRAME_NSIS_EXPECTED_SHA256", p 0)'
  System::Call 'kernel32::SetEnvironmentVariableW(w "SWOOFRAME_NSIS_PACKAGE_PATH", p 0)'
  ${If} $UpdateHashResult != 0
    SetErrorLevel 5
    Abort
  ${EndIf}
FunctionEnd

!macro MoveUpdateDirectory source destination name failure
  IfFileExists "${source}\${name}\*.*" 0 +4
  ClearErrors
  Rename "${source}\${name}" "${destination}\${name}"
  IfErrors ${failure}
!macroend

!macro MoveUpdateRuntime source destination failure
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "platforms" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "imageformats" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "iconengines" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "styles" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "printsupport" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "sqldrivers" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "tls" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "models" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "licenses" ${failure}
  !insertmacro MoveUpdateDirectory "${source}" "${destination}" "_internal" ${failure}

  IfFileExists "${source}\*.dll" 0 move_runtime_done
  ClearErrors
  FindFirst $0 $1 "${source}\*.dll"
  IfErrors ${failure}
  move_runtime_loop:
    ClearErrors
    Rename "${source}\$1" "${destination}\$1"
    IfErrors move_runtime_failed
    FindNext $0 $1
    IfErrors move_runtime_close
    Goto move_runtime_loop
  move_runtime_failed:
    FindClose $0
    Goto ${failure}
  move_runtime_close:
    FindClose $0
  move_runtime_done:
    ; FindNext sets the error flag at normal end-of-enumeration.
    ClearErrors
!macroend

Function RestoreUpdateBackup
  !insertmacro MoveUpdateRuntime "$UpdateBackup\runtime_snapshot" "$INSTDIR" restore_backup_failed
  ClearErrors
  Rename "$UpdateBackup\${APP_EXE}" "$INSTDIR\${APP_EXE}"
  Return

  restore_backup_failed:
    SetErrors
FunctionEnd

Function PrepareAppUpdate
  StrCpy $UpdateBackup "$INSTDIR\.swooframe-update"
  ; Reserve the backup directory exclusively; preserve any unfinished prior rollback state.
  System::Call 'kernel32::CreateDirectoryW(w "$UpdateBackup", p 0) i .r0'
  ${If} $0 == 0
    SetErrorLevel 2
    Abort
  ${EndIf}

  ClearErrors
  CreateDirectory "$UpdateBackup\runtime_snapshot"
  IfErrors update_backup_error
  ClearErrors
  Rename "$INSTDIR\${APP_EXE}" "$UpdateBackup\${APP_EXE}"
  IfErrors update_backup_error

  !insertmacro MoveUpdateRuntime "$INSTDIR" "$UpdateBackup\runtime_snapshot" update_backup_interrupted
  Delete "$INSTDIR\.swooframe-update-complete"
  StrCpy $UpdatePrepared 1
  Return

  update_backup_interrupted:
    ; Payload extraction has not begun. Put back only files already moved.
    Call RestoreUpdateBackup
    IfErrors update_backup_recovery_error
  update_backup_error:
    RMDir "$UpdateBackup\runtime_snapshot"
    RMDir "$UpdateBackup"
    SetErrorLevel 2
    Abort
  update_backup_recovery_error:
    SetErrorLevel 4
    Abort
FunctionEnd

!macro RemoveUpdatedDirectory name
  IfFileExists "$INSTDIR\${name}\*.*" 0 +4
  ClearErrors
  RMDir /r "$INSTDIR\${name}"
  IfErrors update_restore_error
!macroend

Function RestoreAppUpdate
  ${If} $UpdatePrepared != 1
    Return
  ${EndIf}
  StrCpy $UpdatePrepared 0

  ; Retire newly unpacked executable & runtime DLLs without touching user data/ or portable.flag.
  SetOutPath "$INSTDIR"
  IfFileExists "$INSTDIR\${APP_EXE}" 0 +4
  ClearErrors
  Delete "$INSTDIR\${APP_EXE}"
  IfErrors update_restore_error
  IfFileExists "$INSTDIR\*.dll" 0 +4
  ClearErrors
  Delete "$INSTDIR\*.dll"
  IfErrors update_restore_error
  !insertmacro RemoveUpdatedDirectory "platforms"
  !insertmacro RemoveUpdatedDirectory "imageformats"
  !insertmacro RemoveUpdatedDirectory "iconengines"
  !insertmacro RemoveUpdatedDirectory "styles"
  !insertmacro RemoveUpdatedDirectory "printsupport"
  !insertmacro RemoveUpdatedDirectory "sqldrivers"
  !insertmacro RemoveUpdatedDirectory "tls"
  !insertmacro RemoveUpdatedDirectory "models"
  !insertmacro RemoveUpdatedDirectory "licenses"
  !insertmacro RemoveUpdatedDirectory "_internal"

  Call RestoreUpdateBackup
  IfErrors update_restore_error
  ClearErrors
  RMDir /r "$UpdateBackup"
  IfErrors update_restore_error
  ClearErrors
  FileOpen $0 "$INSTDIR\.swooframe-update-failed" w
  IfErrors update_restore_error
  FileWrite $0 "${APP_VERSION}"
  FileClose $0
  IfErrors update_restore_error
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
