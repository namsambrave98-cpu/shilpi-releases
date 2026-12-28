; Design Studio's BIM add-on as a setup of its own, for PCs without a connection: puts Lapin into the
; installed Design Studio. Built by .github/workflows/bim-addon.yml:
;   makensis -DFILES=<folder holding Lapin\> -DOUT=<setup.exe> bim-addon.nsi
Unicode true
!include "LogicLib.nsh"
Name "Design Studio BIM add-on"
OutFile "${OUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Design Studio"
InstallDirRegKey HKCU "Software\Design Studio" "InstallDir"
SetCompressor /SOLID lzma
Page instfiles

Function .onInit
  ${IfNot} ${FileExists} "$INSTDIR\bin\*.exe"
    MessageBox MB_OK|MB_ICONSTOP "Install Design Studio first, then run this again."
    Abort
  ${EndIf}
FunctionEnd

Section
  SetOutPath "$INSTDIR\bim"
  File /r "${FILES}\*.*"
SectionEnd
