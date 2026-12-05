Unicode true
RequestExecutionLevel user
ManifestSupportedOS Win10
SetCompressor /SOLID lzma
Name "Pasiu"
OutFile "${PASIU_SETUP}"
InstallDir "$LOCALAPPDATA\Programs\Pasiu"
Icon "pasiu.ico"
UninstallIcon "pasiu.ico"
VIProductVersion "${PASIU_VERSION}.0"
VIAddVersionKey /LANG=1033 "ProductName" "Pasiu"
VIAddVersionKey /LANG=1033 "FileDescription" "Pasiu Setup"
VIAddVersionKey /LANG=1033 "FileVersion" "${PASIU_VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "Pasiu contributors"

!include MUI2.nsh
!include WinVer.nsh
!include x64.nsh

!define uninstallKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\Pasiu"
!define MUI_ICON "pasiu.ico"
!define MUI_UNICON "pasiu.ico"
!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Pasiu.exe"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Polish"
LangString NeedsWindows ${LANG_ENGLISH} "Pasiu requires 64-bit Windows 10 version 1809 or newer, or Windows 11."
LangString NeedsWindows ${LANG_POLISH} "Pasiu wymaga 64-bitowego Windows 10 w wersji 1809 lub nowszej albo Windows 11."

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

Section "Pasiu"
    SetOutPath "$INSTDIR"
    File /oname=Pasiu.exe "${PASIU_BINARY}"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortCut "$SMPROGRAMS\Pasiu.lnk" "$INSTDIR\Pasiu.exe"
    WriteRegStr HKCU "${uninstallKey}" "DisplayName" "Pasiu"
    WriteRegStr HKCU "${uninstallKey}" "DisplayVersion" "${PASIU_VERSION}"
    WriteRegStr HKCU "${uninstallKey}" "Publisher" "Pasiu"
    WriteRegStr HKCU "${uninstallKey}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${uninstallKey}" "DisplayIcon" '"$INSTDIR\Pasiu.exe",0'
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
    Delete "$INSTDIR\Pasiu.exe"
    IfErrors 0 +3
        SetErrorLevel 1
        Abort
    Delete "$SMPROGRAMS\Pasiu.lnk"
    DeleteRegKey HKCU "${uninstallKey}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
