!include "MUI2.nsh"
!include "LogicLib.nsh"

Name "MeepleMind"
OutFile "MeepleMind-Setup.exe"
InstallDir "$PROGRAMFILES64\MeepleMind"
InstallDirRegKey HKLM "Software\MeepleMind" "Install_Dir"
RequestExecutionLevel admin

!define MUI_WELCOMEPAGE_TITLE "Welcome to MeepleMind"
!define MUI_WELCOMEPAGE_TEXT "This wizard will install MeepleMind and set up your workspace in Documents\MeepleMind.$\n$\nMeepleMind runs as a local web server — after installation, launch it from the Start Menu and it will open automatically in your browser at http://localhost:8080."
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open MeepleMind workspace"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION OpenWorkspace
!define MUI_FINISHPAGE_RUN "$INSTDIR\meeple-launcher.bat"
!define MUI_FINISHPAGE_RUN_TEXT "Launch MeepleMind"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ── Main install ──────────────────────────────────────────────────────────────
Section "MeepleMind" SecMain
    SectionIn RO

    SetOutPath "$INSTDIR"
    File "meeple.exe"
    File /nonfatal "*.dll"
    File "meeple-launcher.bat"
    File "LICENSE"

    SetOutPath "$INSTDIR\scripts"
    File /r "scripts\*"

    ; Create user workspace
    CreateDirectory "$DOCUMENTS\MeepleMind"
    CreateDirectory "$DOCUMENTS\MeepleMind\scripts"
    CreateDirectory "$DOCUMENTS\MeepleMind\scripts\lib"
    CreateDirectory "$DOCUMENTS\MeepleMind\sessions"

    ; Copy default scripts on first install
    IfFileExists "$DOCUMENTS\MeepleMind\scripts\azul_logic.lua" skip_scripts 0
        CopyFiles /SILENT "$INSTDIR\scripts\*" "$DOCUMENTS\MeepleMind\scripts\"
    skip_scripts:

    ; Start Menu
    CreateDirectory "$SMPROGRAMS\MeepleMind"
    CreateShortcut "$SMPROGRAMS\MeepleMind\MeepleMind.lnk" \
        "$INSTDIR\meeple-launcher.bat" "" "$INSTDIR\meeple.exe" 0
    CreateShortcut "$SMPROGRAMS\MeepleMind\Workspace.lnk" "$DOCUMENTS\MeepleMind"
    CreateShortcut "$SMPROGRAMS\MeepleMind\Uninstall.lnk" "$INSTDIR\Uninstall.exe"

    ; Desktop shortcut
    CreateShortcut "$DESKTOP\MeepleMind.lnk" \
        "$INSTDIR\meeple-launcher.bat" "" "$INSTDIR\meeple.exe" 0

    ; Registry
    WriteRegStr HKLM "Software\MeepleMind" "Install_Dir" "$INSTDIR"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "DisplayName" "MeepleMind"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "DisplayVersion" "MEEPLE_VERSION"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "Publisher" "Massimo Bernava"
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "NoModify" 1
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind" \
        "NoRepair" 1

    WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd

; ── Uninstall ─────────────────────────────────────────────────────────────────
Section "Uninstall"
    Delete "$INSTDIR\meeple.exe"
    Delete "$INSTDIR\*.dll"
    Delete "$INSTDIR\meeple-launcher.bat"
    Delete "$INSTDIR\LICENSE"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir /r "$INSTDIR\scripts"
    RMDir "$INSTDIR"

    Delete "$DESKTOP\MeepleMind.lnk"
    RMDir /r "$SMPROGRAMS\MeepleMind"

    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeepleMind"
    DeleteRegKey HKLM "Software\MeepleMind"

    ; Documents\MeepleMind intentionally NOT deleted (user data)
SectionEnd

Function OpenWorkspace
    ExecShell "open" "$DOCUMENTS\MeepleMind"
FunctionEnd
