; Design Studio's BIM library as a setup of its own, for PCs without a connection: puts the types, parts and
; models into a bim-library folder of the installed Design Studio, removable on its own from Windows Settings.
; Built by .github/workflows/bim-library.yml:
;   makensis -DFILES=<folder holding the built library> -DOUT=<setup.exe> bim-library.nsi
Unicode true
!include "LogicLib.nsh"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\DesignStudioBIMLibrary"
Name "Design Studio BIM library"
OutFile "${OUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Design Studio"
InstallDirRegKey HKCU "Software\Design Studio" "InstallDir"
SetCompressor /SOLID lzma
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

Function .onInit
  ${IfNot} ${FileExists} "$INSTDIR\bin\*.exe"
    MessageBox MB_OK|MB_ICONSTOP "Install Design Studio first, then run this again." /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

Section
  SetOutPath "$INSTDIR\bim-library"
  File /r "${FILES}\*.*"
  WriteUninstaller "$INSTDIR\bim-library\Uninstall.exe"
  WriteRegStr HKCU "${UNKEY}" "DisplayName" "Design Studio BIM library"
  WriteRegStr HKCU "${UNKEY}" "Publisher" "Design Studio"
  WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\bim-library\Uninstall.exe"'
  WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
SectionEnd

; Here $INSTDIR is the bim-library folder itself. Only what the setup put there is removed.
Section "Uninstall"
  RMDir /r "$INSTDIR\models"
  Delete "$INSTDIR\design-studio-*.lapintypes"
  Delete "$INSTDIR\design-studio-*.lapinprofiles"
  Delete "$INSTDIR\CREDITS.md"
  Delete "$INSTDIR\CREDITS-models.md"
  Delete "$INSTDIR\SHA256SUMS"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "${UNKEY}"
SectionEnd
