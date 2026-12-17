!addplugindir /x86-unicode "${SETUP_THEME_DIR}"

!define MUI_PAGE_CUSTOMFUNCTION_SHOW ShowSetupOptions
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE SaveSetupOptions
!insertmacro MUI_PAGE_DIRECTORY
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ShowSetupProgress
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN_TEXT "$(LaunchApp)"
!define MUI_FINISHPAGE_TITLE "$(SetupDone)"
!define MUI_FINISHPAGE_TEXT "$(SetupTip)"
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ShowSetupFinish
!insertmacro MUI_PAGE_FINISH

!macro SetupPageCallbacks
  LangString SetupTitle ${LANG_SIMPCHINESE} "安装 衔帧 ${APP_NAME}"
  LangString SetupTitle ${LANG_ENGLISH} "Install ${APP_NAME}"
  LangString SetupSubtitle ${LANG_SIMPCHINESE} "截图、贴图、文字识别与录屏"
  LangString SetupSubtitle ${LANG_ENGLISH} "Capture, pin, recognize text and record your screen"
  LangString SetupPath ${LANG_SIMPCHINESE} "安装位置"
  LangString SetupPath ${LANG_ENGLISH} "Install location"
  LangString SetupDesktop ${LANG_SIMPCHINESE} "创建桌面快捷方式"
  LangString SetupDesktop ${LANG_ENGLISH} "Create a desktop shortcut"
  LangString SetupStartup ${LANG_SIMPCHINESE} "登录 Windows 时启动"
  LangString SetupStartup ${LANG_ENGLISH} "Start when I sign in to Windows"
  LangString SetupWorking ${LANG_SIMPCHINESE} "正在安装 衔帧 ${APP_NAME}"
  LangString SetupWorking ${LANG_ENGLISH} "Installing ${APP_NAME}"
  LangString SetupWait ${LANG_SIMPCHINESE} "正在准备应用和离线识别组件，请稍候。"
  LangString SetupWait ${LANG_ENGLISH} "Preparing the app and offline text recognition."
  LangString SetupDone ${LANG_SIMPCHINESE} "衔帧 ${APP_NAME} 已安装"
  LangString SetupDone ${LANG_ENGLISH} "${APP_NAME} is ready"
  LangString SetupTip ${LANG_SIMPCHINESE} "从系统托盘打开配置，查看或修改截图快捷键。"
  LangString SetupTip ${LANG_ENGLISH} "Open Settings from the system tray to review or edit your shortcuts."
  LangString SetupInstalled ${LANG_SIMPCHINESE} "安装位置"
  LangString SetupInstalled ${LANG_ENGLISH} "Installed in"
  LangString LaunchAppReady ${LANG_SIMPCHINESE} "已启动，可从系统托盘打开。"
  LangString LaunchAppReady ${LANG_ENGLISH} "Already running in the system tray."
  LangString LaunchApp ${LANG_SIMPCHINESE} "立即启动 衔帧 ${APP_NAME}"
  LangString LaunchApp ${LANG_ENGLISH} "Launch ${APP_NAME} now"

  Function ShowSetupOptions
    SetupTheme::Page /NOUNLOAD $mui.DirectoryPage 0 "v${APP_VERSION}   ·   x64" "$(SetupTitle)" "$(SetupSubtitle)" "$(SetupPath)" "$(SetupDesktop)" "$(SetupStartup)"
    GetDlgItem $0 $mui.DirectoryPage 2001
    GetDlgItem $1 $mui.DirectoryPage 2002
    ${If} ${SectionIsSelected} ${SecDesktop}
      SendMessage $0 ${BM_SETCHECK} ${BST_CHECKED} 0
    ${EndIf}
    ${If} ${SectionIsSelected} ${SecAutorun}
      SendMessage $1 ${BM_SETCHECK} ${BST_CHECKED} 0
    ${EndIf}
  FunctionEnd

  Function SaveSetupOptions
    GetDlgItem $0 $mui.DirectoryPage 2001
    GetDlgItem $1 $mui.DirectoryPage 2002
    SendMessage $0 ${BM_GETCHECK} 0 0 $2
    ${If} $2 == ${BST_CHECKED}
      !insertmacro SelectSection ${SecDesktop}
    ${Else}
      !insertmacro UnselectSection ${SecDesktop}
    ${EndIf}
    SendMessage $1 ${BM_GETCHECK} 0 0 $2
    ${If} $2 == ${BST_CHECKED}
      !insertmacro SelectSection ${SecAutorun}
    ${Else}
      !insertmacro UnselectSection ${SecAutorun}
    ${EndIf}
  FunctionEnd

  Function ShowSetupProgress
    SetupTheme::Page /NOUNLOAD $mui.InstFilesPage 1 "v${APP_VERSION}   ·   x64" "$(SetupWorking)" "$(SetupWait)"
  FunctionEnd

  Function ShowSetupFinish
    SetupTheme::Page /NOUNLOAD $mui.FinishPage 2 "v${APP_VERSION}   ·   x64" "$(SetupDone)" "$(SetupTip)" $mui.FinishPage.Run "$INSTDIR" "$(SetupInstalled)" "$(LaunchAppReady)"
    ${If} $PortableTestMode == 1
    ${OrIf} $UpdateBackup != ""
      SendMessage $mui.FinishPage.Run ${BM_SETCHECK} ${BST_UNCHECKED} 0
      ShowWindow $mui.FinishPage.Run ${SW_HIDE}
      ${If} $UpdateBackup != ""
        GetDlgItem $0 $mui.FinishPage 2005
        ShowWindow $0 ${SW_SHOW}
      ${EndIf}
    ${EndIf}
  FunctionEnd
!macroend
