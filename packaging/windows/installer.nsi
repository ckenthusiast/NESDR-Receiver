Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"

!define APPNAME "NESDR Receiver"
!define APPDIR "NESDR-Receiver"
!define VERSION "1.0.24"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\NESDR-Receiver"
# Build inputs can be overridden on the makensis command line, e.g.
#   makensis -DSTAGE=/path/to/NESDR-Receiver -DZADIG=/path/to/zadig-2.9.exe -DOUTFILE=NESDR-Receiver-v24-Setup.exe installer.nsi
!ifndef STAGE
  !define STAGE "stage"
!endif
!ifndef ZADIG
  !define ZADIG "zadig/zadig-2.9.exe"
!endif
!ifndef OUTFILE
  !define OUTFILE "NESDR-Receiver-v24-Setup.exe"
!endif

Name "${APPNAME}"
OutFile "${OUTFILE}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\${APPDIR}"
SetCompressor /SOLID lzma
BrandingText "${APPNAME} v24"

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\nesdr-receiver.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch ${APPNAME}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Function .onInit
  SetRegView 64
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

Section "NESDR Receiver (Core App, Unified WinUSB SDR + DVB-T & Bundled FFmpeg)" SecCore
  SectionIn RO
  ; Close a running copy so files can be replaced
  nsExec::ExecToLog 'taskkill /IM nesdr-receiver.exe /F'
  Pop $0

  ; Clean up legacy v18 BDA helper files if upgrading
  Delete "$INSTDIR\drivers\install-bda-driver.cmd"
  RMDir /r "$INSTDIR\drivers\rtl2832u-bda"
  Delete "$SMPROGRAMS\${APPNAME}\Install NESDR DVB-T BDA Driver.lnk"

  SetOutPath "$INSTDIR"
  File "${STAGE}/nesdr-receiver.exe"
  File "${STAGE}/rtlsdr.dll"
  File "${STAGE}/ffmpeg.exe"
  File "${STAGE}/FFMPEG-LICENSE.txt"
  File "${STAGE}/FFMPEG-SOURCE.txt"
  File "${STAGE}/ZADIG.md"
  File "${STAGE}/DRIVERS.md"
  SetOutPath "$INSTDIR\fonts"
  File "${STAGE}/fonts/*.*"
  SetOutPath "$INSTDIR\freqdb"
  File "${STAGE}/freqdb/*.*"
  SetOutPath "$INSTDIR\civilian_radio"
  File "${STAGE}/civilian_radio/*.*"

  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\nesdr-receiver.exe" "" "$INSTDIR\nesdr-receiver.exe" 0
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
  CreateShortcut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\nesdr-receiver.exe" "" "$INSTDIR\nesdr-receiver.exe" 0
SectionEnd

Section "Zadig 2.9 (WinUSB Driver — Radio/SDR + DVB-T TV)" SecZadig
  SetOutPath "$INSTDIR\drivers"
  File "/oname=zadig.exe" "${ZADIG}"
  SetOutPath "$INSTDIR"
  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Install NESDR WinUSB Driver (Zadig).lnk" "$INSTDIR\drivers\zadig.exe" "" "$INSTDIR\drivers\zadig.exe" 0
  ; Launch Zadig for the user (never during a silent install)
  ${Unless} ${Silent}
    ExecShell "runas" "$INSTDIR\drivers\zadig.exe"
  ${EndUnless}
SectionEnd

Section "-Registry"
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTKEY}" "Publisher" "Daniel Foreman"
  WriteRegStr HKCU "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\nesdr-receiver.exe"
  WriteRegStr HKCU "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "EstimatedSize" $0
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecCore} "NESDR Receiver program with unified WinUSB SDR + DVB-T Freeview SD support, bundled LGPL FFmpeg decoder for TV & Freeview radio, RTL-SDR runtime (rtlsdr.dll), fonts, frequency databases, shortcuts and uninstaller."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecZadig} "Installs official Zadig 2.9 to $INSTDIR\drivers\zadig.exe. WinUSB is the only driver needed for both Radio/SDR and DVB-T Freeview SD TV."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  nsExec::ExecToLog 'taskkill /IM nesdr-receiver.exe /F'
  Pop $0
  nsExec::ExecToLog 'taskkill /IM zadig.exe /F'
  Pop $0

  Delete "$INSTDIR\nesdr-receiver.exe"
  Delete "$INSTDIR\rtlsdr.dll"
  Delete "$INSTDIR\ffmpeg.exe"
  Delete "$INSTDIR\FFMPEG-LICENSE.txt"
  Delete "$INSTDIR\FFMPEG-SOURCE.txt"
  Delete "$INSTDIR\ZADIG.md"
  Delete "$INSTDIR\DRIVERS.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir /r "$INSTDIR\fonts"
  RMDir /r "$INSTDIR\freqdb"
  RMDir /r "$INSTDIR\civilian_radio"
  Delete "$INSTDIR\drivers\zadig.exe"
  Delete "$INSTDIR\drivers\install-bda-driver.cmd"
  RMDir /r "$INSTDIR\drivers\rtl2832u-bda"
  RMDir "$INSTDIR\drivers"
  RMDir "$INSTDIR"

  Delete "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk"
  Delete "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk"
  Delete "$SMPROGRAMS\${APPNAME}\Install NESDR WinUSB Driver (Zadig).lnk"
  Delete "$SMPROGRAMS\${APPNAME}\Install NESDR DVB-T BDA Driver.lnk"
  RMDir "$SMPROGRAMS\${APPNAME}"
  Delete "$DESKTOP\${APPNAME}.lnk"

  DeleteRegKey HKCU "${UNINSTKEY}"
SectionEnd
