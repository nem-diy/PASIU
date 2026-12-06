Unicode true
RequestExecutionLevel user
ManifestSupportedOS Win10
SetCompressor /SOLID lzma
Name "PASIU"
OutFile "${PASIU_SETUP}"
InstallDir "$LOCALAPPDATA\Programs\Pasiu"
Icon "pasiu.ico"
UninstallIcon "pasiu.ico"
VIProductVersion "${PASIU_VERSION}.0"
VIAddVersionKey /LANG=1033 "ProductName" "PASIU"
VIAddVersionKey /LANG=1033 "FileDescription" "PASIU Setup"
VIAddVersionKey /LANG=1033 "FileVersion" "${PASIU_VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "PASIU contributors"

!include MUI2.nsh
!include WinVer.nsh
!include x64.nsh

!define uninstallKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\Pasiu"
!define MUI_ICON "pasiu.ico"
!define MUI_UNICON "pasiu.ico"
!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\PASIU.exe"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Polish"
LangString NeedsWindows ${LANG_ENGLISH} "PASIU requires 64-bit Windows 10 version 1809 or newer, or Windows 11."
LangString NeedsWindows ${LANG_POLISH} "PASIU wymaga 64-bitowego Windows 10 w wersji 1809 lub nowszej albo Windows 11."

Function .onInit
    !insertmacro MUI_LANGDLL_DISPLAY
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastBuild} 17763
        MessageBox MB_ICONSTOP|MB_OK "$(NeedsWindows)" /SD IDOK
        SetErrorLevel 1
        Abort
    ${EndIf}
    SetRegView 64
    SetShellVarContext current
FunctionEnd

Section "PASIU"
    SetOutPath "$INSTDIR"
    File /oname=PASIU.exe "${PASIU_BINARY}"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortCut "$SMPROGRAMS\PASIU.lnk" "$INSTDIR\PASIU.exe"
    WriteRegStr HKCU "${uninstallKey}" "DisplayName" "PASIU"
    WriteRegStr HKCU "${uninstallKey}" "DisplayVersion" "${PASIU_VERSION}"
    WriteRegStr HKCU "${uninstallKey}" "Publisher" "PASIU"
    WriteRegStr HKCU "${uninstallKey}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${uninstallKey}" "DisplayIcon" '"$INSTDIR\PASIU.exe",0'
    WriteRegStr HKCU "${uninstallKey}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${uninstallKey}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${uninstallKey}" "NoModify" 1
    WriteRegDWORD HKCU "${uninstallKey}" "NoRepair" 1
    WriteRegDWORD HKCU "${uninstallKey}" "Language" $LANGUAGE
SectionEnd

Function un.onInit
    SetRegView 64
    SetShellVarContext current
    ReadRegDWORD $0 HKCU "${uninstallKey}" "Language"
    ${If} $0 != ""
        StrCpy $LANGUAGE $0
    ${EndIf}
FunctionEnd

Section "Uninstall"
    ClearErrors
    Delete "$INSTDIR\PASIU.exe"
    IfErrors 0 +3
        SetErrorLevel 1
        Abort
    Delete "$SMPROGRAMS\PASIU.lnk"
    DeleteRegKey HKCU "${uninstallKey}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
