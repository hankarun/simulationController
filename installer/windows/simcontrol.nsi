; SimControl Windows installer with selectable modules (NSIS 3).
;
; Built by the CMake "installer" target (cmake/BuildInstaller.cmake), which stages every install
; component in ${STAGE}/<component>/ and runs:
;   makensis -DVERSION=0.1.0 -DSTAGE=<stage dir> -DOUTFILE=<setup.exe> simcontrol.nsi
;
; Layout on the PC
;   %ProgramFiles%\SimControl\bin\        programs, Qt and MSVC runtime
;   %ProgramFiles%\SimControl\docs\       PDF manual (optional)
;   %ProgramFiles%\SimControl\docs\html\  documentation as web pages (optional)
;   %ProgramData%\SimControl\configs\     agent.toml, orchestrator.toml, base\, systems\  (kept on upgrade)
;   %ProgramData%\SimControl\logs\, data\ written by the programs (their working directory)
;
; Command line (also for silent roll-out with /S)
;   /AGENT /ORCHESTRATOR /TOOLS /DOCS /WEBDOCS
;                                       install only these modules (default: the page's selection,
;                                       or on an upgrade the modules installed before)
;   /NOAUTOSTART                        do not start the programs at logon
;   /NOFIREWALL                         do not add Windows Firewall rules
;   /D=C:\path                          install folder (must be last)
; Example: SimControl-0.1.0-setup.exe /S /AGENT

Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma

!ifndef STAGE
  !error "STAGE is not set: makensis -DSTAGE=<stage dir> (use the CMake 'installer' target)"
!endif
!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef OUTFILE
  !define OUTFILE "SimControl-${VERSION}-setup.exe"
!endif

!define PRODUCT     "SimControl"
!define PUBLISHER   "SimControl"
!define REG_KEY     "Software\SimControl"
!define UNINST_KEY  "Software\Microsoft\Windows\CurrentVersion\Uninstall\SimControl"
!define WEB_URL     "http://localhost:8080/"
!define FW_AGENT    "SimControl Agent"
!define FW_ORCH     "SimControl Orchestrator"

!if /FileExists "${STAGE}\docs\docs\simcontrol-docs.pdf"
  !define HAVE_DOCS
!endif
!if /FileExists "${STAGE}\webdocs\docs\html\index.html"
  !define HAVE_WEBDOCS
!endif

!include MUI2.nsh
!include Sections.nsh
!include FileFunc.nsh
!include LogicLib.nsh
!include x64.nsh

Name "${PRODUCT} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${PRODUCT}"
RequestExecutionLevel admin
BrandingText "${PRODUCT} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIFileVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${PRODUCT} setup"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "LegalCopyright" "${PUBLISHER}"

Var DataDir   ; %ProgramData%\SimControl

; ---------------------------------------------------------------- pages

!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_WELCOMEPAGE_TEXT "This installs ${PRODUCT} ${VERSION}.$\r$\n$\r$\n\
Choose the modules for this PC on the next page:$\r$\n\
  - Agent on every simulator PC$\r$\n\
  - Orchestrator on the one central PC$\r$\n$\r$\n\
Configuration, logs and data are kept in $\"ProgramData\SimControl$\"; existing configuration files are never overwritten."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Start the installed programs now"
!define MUI_FINISHPAGE_RUN_FUNCTION StartNow
!define MUI_FINISHPAGE_SHOWREADME
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open the configuration folder"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION OpenConfigFolder
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ---------------------------------------------------------------- helpers

; Running programs lock their files. Stopping the agent also ends the simulator apps it started
; (they live in its job object).
!macro STOP_PROGRAMS
  nsExec::Exec '"$SYSDIR\taskkill.exe" /F /IM simclient.exe'
  Pop $0
  nsExec::Exec '"$SYSDIR\taskkill.exe" /F /IM simorchestrator.exe'
  Pop $0
  Sleep 500
!macroend

!macro FIREWALL_REMOVE NAME
  nsExec::Exec '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="${NAME}"'
  Pop $0
!macroend

!macro FIREWALL_ADD NAME PROGRAM
  !insertmacro FIREWALL_REMOVE "${NAME}"
  nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall add rule name="${NAME}" dir=in action=allow program="${PROGRAM}" enable=yes profile=any'
  Pop $0
!macroend

; ---------------------------------------------------------------- sections

Section "-Common" SecCommon
  SetShellVarContext all
  !insertmacro STOP_PROGRAMS

  ; MSVC runtime (app-local)
  SetOutPath "$INSTDIR"
  File /nonfatal /r "${STAGE}\runtime\*.*"

  ; Writable folders for the programs; they run as the logged-in user.
  CreateDirectory "$DataDir\configs"
  CreateDirectory "$DataDir\logs"
  CreateDirectory "$DataDir\data"
  nsExec::Exec '"$SYSDIR\icacls.exe" "$DataDir" /grant *S-1-5-32-545:(OI)(CI)M /T /Q'
  Pop $0

  CreateDirectory "$SMPROGRAMS\${PRODUCT}"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortCut "$SMPROGRAMS\${PRODUCT}\Uninstall ${PRODUCT}.lnk" "$INSTDIR\uninstall.exe"

  WriteRegStr HKLM "${REG_KEY}" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${REG_KEY}" "DataDir" "$DataDir"
  WriteRegStr HKLM "${REG_KEY}" "Version" "${VERSION}"
SectionEnd

SectionGroup /e "Agent (simclient)" GrpAgent
  Section "Agent" SecAgent
    SetOutPath "$INSTDIR"
    File /r /x configs "${STAGE}\agent\*.*"
    SetOutPath "$DataDir\configs"
    SetOverwrite off
    File "${STAGE}\agent\configs\agent.toml"
    SetOverwrite on

    SetOutPath "$DataDir"   ; working directory of the shortcut: logs\ goes here
    CreateShortCut "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Agent.lnk" "$INSTDIR\bin\simclient.exe" \
      '--config "$DataDir\configs\agent.toml"' "$INSTDIR\bin\simclient.exe" 0
    WriteRegDWORD HKLM "${REG_KEY}" "Agent" 1
  SectionEnd

  Section "Start at logon" SecAgentAuto
    SetOutPath "$DataDir"
    CreateShortCut "$SMSTARTUP\${PRODUCT} Agent.lnk" "$INSTDIR\bin\simclient.exe" \
      '--config "$DataDir\configs\agent.toml"' "$INSTDIR\bin\simclient.exe" 0
  SectionEnd

  Section "Windows Firewall rule" SecAgentFw
    !insertmacro FIREWALL_ADD "${FW_AGENT}" "$INSTDIR\bin\simclient.exe"
  SectionEnd
SectionGroupEnd

SectionGroup /e "Orchestrator (simorchestrator)" GrpOrch
  Section /o "Orchestrator + controller web app" SecOrch
    SetOutPath "$INSTDIR"
    File /r /x configs "${STAGE}\orchestrator\*.*"
    SetOutPath "$DataDir\configs"
    SetOverwrite off
    File /r "${STAGE}\orchestrator\configs\*.*"
    SetOverwrite on

    SetOutPath "$DataDir"   ; working directory: config_root = "configs", data_dir = "data"
    CreateShortCut "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Orchestrator.lnk" "$INSTDIR\bin\simorchestrator.exe" \
      '--config "$DataDir\configs\orchestrator.toml"' "$INSTDIR\bin\simorchestrator.exe" 0
    WriteINIStr "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Controller.url" "InternetShortcut" "URL" "${WEB_URL}"
    WriteRegDWORD HKLM "${REG_KEY}" "Orchestrator" 1
  SectionEnd

  Section /o "Start at logon" SecOrchAuto
    SetOutPath "$DataDir"
    CreateShortCut "$SMSTARTUP\${PRODUCT} Orchestrator.lnk" "$INSTDIR\bin\simorchestrator.exe" \
      '--config "$DataDir\configs\orchestrator.toml"' "$INSTDIR\bin\simorchestrator.exe" 0
  SectionEnd

  Section /o "Windows Firewall rule (agent 7000, web 8080, discovery UDP 7099)" SecOrchFw
    !insertmacro FIREWALL_ADD "${FW_ORCH}" "$INSTDIR\bin\simorchestrator.exe"
  SectionEnd
SectionGroupEnd

Section /o "Release tool (simrelease)" SecTools
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\tools\*.*"
  WriteRegDWORD HKLM "${REG_KEY}" "Tools" 1
SectionEnd

!ifdef HAVE_DOCS
Section "Documentation (PDF)" SecDocs
  SetOutPath "$INSTDIR\docs"
  File "${STAGE}\docs\docs\simcontrol-docs.pdf"
  CreateShortCut "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Documentation.lnk" "$INSTDIR\docs\simcontrol-docs.pdf"
  WriteRegDWORD HKLM "${REG_KEY}" "Docs" 1
SectionEnd
!endif

!ifdef HAVE_WEBDOCS
Section "Documentation (web pages)" SecWebDocs
  RMDir /r "$INSTDIR\docs\html"   ; no stale pages from an older version
  SetOutPath "$INSTDIR\docs\html"
  File /r "${STAGE}\webdocs\docs\html\*.*"
  CreateShortCut "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Documentation (web).lnk" "$INSTDIR\docs\html\index.html"
  WriteRegDWORD HKLM "${REG_KEY}" "WebDocs" 1
SectionEnd
!endif

; Removes what an earlier install put on this PC for modules / options that are now unselected,
; then registers the program in "Apps & features".
Section "-Finish" SecFinish
  ${IfNot} ${SectionIsSelected} ${SecAgent}
    Delete "$INSTDIR\bin\simclient.exe"
    Delete "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Agent.lnk"
    WriteRegDWORD HKLM "${REG_KEY}" "Agent" 0
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecAgentAuto}
    Delete "$SMSTARTUP\${PRODUCT} Agent.lnk"
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecAgentFw}
    !insertmacro FIREWALL_REMOVE "${FW_AGENT}"
  ${EndIf}

  ${IfNot} ${SectionIsSelected} ${SecOrch}
    Delete "$INSTDIR\bin\simorchestrator.exe"
    Delete "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Orchestrator.lnk"
    Delete "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Controller.url"
    WriteRegDWORD HKLM "${REG_KEY}" "Orchestrator" 0
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecOrchAuto}
    Delete "$SMSTARTUP\${PRODUCT} Orchestrator.lnk"
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecOrchFw}
    !insertmacro FIREWALL_REMOVE "${FW_ORCH}"
  ${EndIf}

  ${IfNot} ${SectionIsSelected} ${SecTools}
    Delete "$INSTDIR\bin\simrelease.exe"
    WriteRegDWORD HKLM "${REG_KEY}" "Tools" 0
  ${EndIf}
!ifdef HAVE_DOCS
  ${IfNot} ${SectionIsSelected} ${SecDocs}
    Delete "$INSTDIR\docs\simcontrol-docs.pdf"
    Delete "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Documentation.lnk"
    WriteRegDWORD HKLM "${REG_KEY}" "Docs" 0
  ${EndIf}
!endif
!ifdef HAVE_WEBDOCS
  ${IfNot} ${SectionIsSelected} ${SecWebDocs}
    RMDir /r "$INSTDIR\docs\html"
    Delete "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Documentation (web).lnk"
    WriteRegDWORD HKLM "${REG_KEY}" "WebDocs" 0
  ${EndIf}
!endif
  RMDir "$INSTDIR\docs"   ; only if empty

  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${PRODUCT}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  ${If} ${FileExists} "$INSTDIR\bin\simorchestrator.exe"
    WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\bin\simorchestrator.exe"
  ${Else}
    WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\bin\simclient.exe"
  ${EndIf}
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${GrpAgent} "Runs on every simulator PC: starts and stops the simulation apps for the orchestrator."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAgent} "simclient with tray icon. Finds the orchestrator automatically (UDP discovery)."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAgentAuto} "Start the agent when a user logs on, so the simulator apps run on that user's desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAgentFw} "Allow the orchestrator's discovery replies to reach the agent."
  !insertmacro MUI_DESCRIPTION_TEXT ${GrpOrch} "Install on one central PC: sessions, machine control and the controller web app."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecOrch} "simorchestrator, serving the controller on ${WEB_URL}"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecOrchAuto} "Start the orchestrator when a user logs on."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecOrchFw} "Allow agents and browsers on the network to connect."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecTools} "simrelease: create and check product releases (build machine / orchestrator)."
!ifdef HAVE_DOCS
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDocs} "The complete manual as PDF, linked in the Start menu."
!endif
!ifdef HAVE_WEBDOCS
  !insertmacro MUI_DESCRIPTION_TEXT ${SecWebDocs} "The manual as web pages with search, opened in the browser from the Start menu. Works offline."
!endif
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; ---------------------------------------------------------------- selection logic

; Options of a module only make sense with the module itself.
Function ApplyDependencies
  ${IfNot} ${SectionIsSelected} ${SecAgent}
    !insertmacro UnselectSection ${SecAgentAuto}
    !insertmacro UnselectSection ${SecAgentFw}
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecOrch}
    !insertmacro UnselectSection ${SecOrchAuto}
    !insertmacro UnselectSection ${SecOrchFw}
  ${EndIf}
FunctionEnd

Function .onSelChange
  ; $0 = the section that changed. Selecting a module selects its options;
  ; unselecting it unselects them.
  ${If} $0 == ${SecAgent}
  ${AndIf} ${SectionIsSelected} ${SecAgent}
    !insertmacro SelectSection ${SecAgentAuto}
    !insertmacro SelectSection ${SecAgentFw}
  ${EndIf}
  ${If} $0 == ${SecOrch}
  ${AndIf} ${SectionIsSelected} ${SecOrch}
    !insertmacro SelectSection ${SecOrchAuto}
    !insertmacro SelectSection ${SecOrchFw}
  ${EndIf}
  Call ApplyDependencies
FunctionEnd

!macro SELECT_MODULE SEC AUTO FW
  !insertmacro SelectSection ${SEC}
  !insertmacro SelectSection ${AUTO}
  !insertmacro SelectSection ${FW}
!macroend

!macro UNSELECT_MODULE SEC AUTO FW
  !insertmacro UnselectSection ${SEC}
  !insertmacro UnselectSection ${AUTO}
  !insertmacro UnselectSection ${FW}
!macroend

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "${PRODUCT} needs 64-bit Windows." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  StrCpy $DataDir "$APPDATA\${PRODUCT}"   ; all users: C:\ProgramData\SimControl

  ; Upgrade: same folder, and preselect the modules that are installed.
  ReadRegStr $0 HKLM "${REG_KEY}" "InstallDir"
  ${If} $0 != ""
  ${AndIf} $INSTDIR == "$PROGRAMFILES64\${PRODUCT}"   ; not overridden with /D=
    StrCpy $INSTDIR $0
  ${EndIf}
  ReadRegStr $0 HKLM "${REG_KEY}" "DataDir"
  ${If} $0 != ""
    StrCpy $DataDir $0
  ${EndIf}

  ClearErrors
  ReadRegDWORD $0 HKLM "${REG_KEY}" "Agent"
  ${IfNot} ${Errors}
    ; Installed before: restore that selection (options default to on for a selected module).
    ${If} $0 == 1
      !insertmacro SELECT_MODULE ${SecAgent} ${SecAgentAuto} ${SecAgentFw}
    ${Else}
      !insertmacro UNSELECT_MODULE ${SecAgent} ${SecAgentAuto} ${SecAgentFw}
    ${EndIf}
    ReadRegDWORD $0 HKLM "${REG_KEY}" "Orchestrator"
    ${If} $0 == 1
      !insertmacro SELECT_MODULE ${SecOrch} ${SecOrchAuto} ${SecOrchFw}
    ${EndIf}
    ReadRegDWORD $0 HKLM "${REG_KEY}" "Tools"
    ${If} $0 == 1
      !insertmacro SelectSection ${SecTools}
    ${EndIf}
!ifdef HAVE_DOCS
    ClearErrors
    ReadRegDWORD $0 HKLM "${REG_KEY}" "Docs"
    ${If} $0 == 0
    ${AndIfNot} ${Errors}
      !insertmacro UnselectSection ${SecDocs}
    ${EndIf}
!endif
!ifdef HAVE_WEBDOCS
    ClearErrors
    ReadRegDWORD $0 HKLM "${REG_KEY}" "WebDocs"
    ${If} $0 == 0
    ${AndIfNot} ${Errors}
      !insertmacro UnselectSection ${SecWebDocs}
    ${EndIf}
!endif
  ${EndIf}

  ; Command line: /AGENT /ORCHESTRATOR /TOOLS /DOCS /WEBDOCS select exactly these modules.
  ${GetParameters} $R0
  StrCpy $R1 0   ; any module flag given?
  ClearErrors
  ${GetOptions} $R0 "/AGENT" $R2
  ${IfNot} ${Errors}
    StrCpy $R1 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/ORCHESTRATOR" $R2
  ${IfNot} ${Errors}
    StrCpy $R1 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/TOOLS" $R2
  ${IfNot} ${Errors}
    StrCpy $R1 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/DOCS" $R2
  ${IfNot} ${Errors}
    StrCpy $R1 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/WEBDOCS" $R2
  ${IfNot} ${Errors}
    StrCpy $R1 1
  ${EndIf}

  ${If} $R1 == 1
    !insertmacro UNSELECT_MODULE ${SecAgent} ${SecAgentAuto} ${SecAgentFw}
    !insertmacro UNSELECT_MODULE ${SecOrch} ${SecOrchAuto} ${SecOrchFw}
    !insertmacro UnselectSection ${SecTools}
!ifdef HAVE_DOCS
    !insertmacro UnselectSection ${SecDocs}
!endif
!ifdef HAVE_WEBDOCS
    !insertmacro UnselectSection ${SecWebDocs}
!endif
    ClearErrors
    ${GetOptions} $R0 "/AGENT" $R2
    ${IfNot} ${Errors}
      !insertmacro SELECT_MODULE ${SecAgent} ${SecAgentAuto} ${SecAgentFw}
    ${EndIf}
    ClearErrors
    ${GetOptions} $R0 "/ORCHESTRATOR" $R2
    ${IfNot} ${Errors}
      !insertmacro SELECT_MODULE ${SecOrch} ${SecOrchAuto} ${SecOrchFw}
    ${EndIf}
    ClearErrors
    ${GetOptions} $R0 "/TOOLS" $R2
    ${IfNot} ${Errors}
      !insertmacro SelectSection ${SecTools}
    ${EndIf}
!ifdef HAVE_DOCS
    ClearErrors
    ${GetOptions} $R0 "/DOCS" $R2
    ${IfNot} ${Errors}
      !insertmacro SelectSection ${SecDocs}
    ${EndIf}
!endif
!ifdef HAVE_WEBDOCS
    ClearErrors
    ${GetOptions} $R0 "/WEBDOCS" $R2
    ${IfNot} ${Errors}
      !insertmacro SelectSection ${SecWebDocs}
    ${EndIf}
!endif
  ${EndIf}

  ClearErrors
  ${GetOptions} $R0 "/NOAUTOSTART" $R2
  ${IfNot} ${Errors}
    !insertmacro UnselectSection ${SecAgentAuto}
    !insertmacro UnselectSection ${SecOrchAuto}
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/NOFIREWALL" $R2
  ${IfNot} ${Errors}
    !insertmacro UnselectSection ${SecAgentFw}
    !insertmacro UnselectSection ${SecOrchFw}
  ${EndIf}

  Call ApplyDependencies
FunctionEnd

; Started through Explorer, so the programs run as the logged-in user, not elevated.
Function StartNow
  ${If} ${SectionIsSelected} ${SecOrch}
    Exec '"$WINDIR\explorer.exe" "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Orchestrator.lnk"'
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecAgent}
    Exec '"$WINDIR\explorer.exe" "$SMPROGRAMS\${PRODUCT}\${PRODUCT} Agent.lnk"'
  ${EndIf}
FunctionEnd

Function OpenConfigFolder
  ExecShell "open" "$DataDir\configs"
FunctionEnd

; ---------------------------------------------------------------- uninstaller

Function un.onInit
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Section "Uninstall"
  !insertmacro STOP_PROGRAMS
  !insertmacro FIREWALL_REMOVE "${FW_AGENT}"
  !insertmacro FIREWALL_REMOVE "${FW_ORCH}"

  Delete "$SMSTARTUP\${PRODUCT} Agent.lnk"
  Delete "$SMSTARTUP\${PRODUCT} Orchestrator.lnk"
  RMDir /r "$SMPROGRAMS\${PRODUCT}"

  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\docs"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  ReadRegStr $1 HKLM "${REG_KEY}" "DataDir"
  ${If} $1 != ""
    MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 \
      "Also delete the configuration, logs and data in$\r$\n$1 ?" /SD IDNO IDNO keep
      RMDir /r "$1"
    keep:
  ${EndIf}

  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "${REG_KEY}"
SectionEnd
