; Managed installation files are the executable and PyInstaller runtime directory.
Var UpdateBackup
Var UpdatePrepared

Function PrepareAppUpdate
  StrCpy $UpdateBackup "$INSTDIR\.pixelpin-update"
  ; Reserve the backup directory exclusively. A previous incomplete update must be kept.
  System::Call 'kernel32::CreateDirectoryW(w "$UpdateBackup", p 0) i .r0'
  ${If} $0 == 0
    SetErrorLevel 2
    Abort
  ${EndIf}
  ClearErrors
  Rename "$INSTDIR\${APP_EXE}" "$UpdateBackup\${APP_EXE}"
  IfErrors update_backup_error
  Rename "$INSTDIR\_internal" "$UpdateBackup\_internal"
  IfErrors update_runtime_error
  StrCpy $UpdatePrepared 1
  Return

  update_runtime_error:
    Rename "$UpdateBackup\${APP_EXE}" "$INSTDIR\${APP_EXE}"
  update_backup_error:
    RMDir "$UpdateBackup"
    SetErrorLevel 2
    Abort
FunctionEnd

Function RestoreAppUpdate
  ${If} $UpdatePrepared != 1
    Return
  ${EndIf}
  StrCpy $UpdatePrepared 0
  ; Only retire the newly installed executable and runtime. Settings stay in place.
  SetOutPath "$INSTDIR"
  Delete "$INSTDIR\${APP_EXE}"
  RMDir /r "$INSTDIR\_internal"
  ClearErrors
  Rename "$UpdateBackup\_internal" "$INSTDIR\_internal"
  IfErrors update_restore_error
  Rename "$UpdateBackup\${APP_EXE}" "$INSTDIR\${APP_EXE}"
  IfErrors update_restore_error
  RMDir /r "$UpdateBackup"
  FileOpen $0 "$INSTDIR\.pixelpin-update-failed" w
  ${IfNot} ${Errors}
    FileWrite $0 "${APP_VERSION}"
    FileClose $0
  ${EndIf}
  ${If} $PortableTestMode == 0
    Exec '"$INSTDIR\${APP_EXE}" --tray'
  ${EndIf}
  SetErrorLevel 3
  Return

  update_restore_error:
    ; Preserve any remaining backups for repair if an external lock prevents restoration.
    SetErrorLevel 4
FunctionEnd

Function CheckUpdatedStartup
  ; NSIS is a 32-bit process. STARTUPINFOW and PROCESS_INFORMATION are 68 and 16 bytes.
  System::Call 'kernel32::GlobalAlloc(i 0x40, i 68) p .r0'
  System::Call 'kernel32::GlobalAlloc(i 0x40, i 16) p .r1'
  StrCpy $2 0
  ${If} $0 != 0
  ${AndIf} $1 != 0
    System::Call '*$0(i 68)'
    StrCpy $7 '$\"$INSTDIR\${APP_EXE}$\" --tray --update-health'
    ; Start suspended so all children belong to the same job before execution.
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
