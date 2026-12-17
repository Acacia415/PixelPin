; Interactive upgrades only. Never shut down another installation by name.
; Restart Manager identifies a process by PID and creation time, including
; tray-only Qt applications without a visible top-level window.
Function AskRunningAppToExit
  System::Store S
  GetFullPathName $9 "$INSTDIR\$PreviousExe"
  System::Call 'kernel32::CreateToolhelp32Snapshot(i 2, i 0) p .r0'
  ${If} $0 == -1
    Goto done
  ${EndIf}
  ; PROCESSENTRY32W including the executable name buffer.
  !if ${NSIS_PTR_SIZE} == 8
    StrCpy $8 568
  !else
    StrCpy $8 556
  !endif
  System::Alloc $8
  Pop $1
  ${If} $1 == 0
    Goto closeSnapshot
  ${EndIf}
  System::Call '*$1(i r8)'
  System::Call 'kernel32::Process32FirstW(p r0, p r1) i .r8'
  ${DoWhile} $8 != 0
    System::Call '*$1(i, i, i .r2)'
    System::Call 'kernel32::OpenProcess(i 0x101000, i 0, i r2) p .r3'
    ${If} $3 != 0
      System::Call 'kernel32::QueryFullProcessImageNameW(p r3, i 0, w .r4, *i ${NSIS_MAX_STRLEN}) i .r5'
      ${If} $5 != 0
      ${AndIf} $4 == $9
        MessageBox MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2 "$(RequestAppExit)" IDYES consent IDNO manual
        System::Call 'kernel32::CloseHandle(p r3)'
        System::Free $1
        System::Call 'kernel32::CloseHandle(p r0)'
        System::Store L
        SetErrorLevel 2
        Quit
        consent:
        ; Register only this process. Do not register files shared by other apps.
        System::Call 'kernel32::GetProcessTimes(p r3, *l .r5, *l, *l, *l) i .r4'
        ${If} $4 != 0
          System::Call 'rstrtmgr::RmStartSession(*i .r6, i 0, w .r7) i .r4'
          ${If} $4 == 0
            System::Call '*(i r2, l r5) p .r8'
            System::Call 'rstrtmgr::RmRegisterResources(i r6, i 0, p 0, i 1, p r8, i 0, p 0) i .r4'
            System::Free $8
            ${If} $4 == 0
              ; Zero flags, never RmForceShutdown.
              System::Call 'rstrtmgr::RmShutdown(i r6, i 0, p 0) i .r4'
              System::Call 'kernel32::WaitForSingleObject(p r3, i 2500)'
            ${EndIf}
            System::Call 'rstrtmgr::RmEndSession(i r6)'
          ${EndIf}
        ${EndIf}
        manual:
        System::Call 'kernel32::CloseHandle(p r3)'
        ${ExitDo}
      ${EndIf}
      System::Call 'kernel32::CloseHandle(p r3)'
    ${EndIf}
    System::Call 'kernel32::Process32NextW(p r0, p r1) i .r8'
  ${Loop}
  System::Free $1
  closeSnapshot:
  System::Call 'kernel32::CloseHandle(p r0)'
  done:
  System::Store L
FunctionEnd

Function WaitForWritableInstallation
  StrCpy $1 0
  check:
  System::Call 'kernel32::CreateFileW(w "$INSTDIR\$PreviousExe", i 0x40000000, i 0, p 0, i 3, i 0x80, p 0) p .r0'
  ${If} $0 != -1
    System::Call 'kernel32::CloseHandle(p r0)'
    ClearErrors
    Return
  ${EndIf}
  IfSilent cancel
  ${If} $1 == 0
    StrCpy $1 1
    Call AskRunningAppToExit
    Goto check
  ${EndIf}
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(ExistingInstallBusy)" IDRETRY check
  cancel:
  SetErrorLevel 2
  Quit
FunctionEnd
