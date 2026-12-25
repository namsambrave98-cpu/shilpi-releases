; Shilpi's BIM add-on as a setup of its own, for PCs without a connection: puts Lapin into the
; installed Shilpi. Built by .github/workflows/bim-addon.yml:
;   makensis -DFILES=<folder holding Lapin\> -DOUT=<setup.exe> bim-addon.nsi
Unicode true
!include "LogicLib.nsh"
Name "Shilpi BIM add-on"
OutFile "${OUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Shilpi"
InstallDirRegKey HKCU "Software\Shilpi" "InstallDir"
SetCompressor /SOLID lzma
Page instfiles

Function .onInit
  ${IfNot} ${FileExists} "$INSTDIR\bin\*.exe"
    MessageBox MB_OK|MB_ICONSTOP "Install Shilpi first, then run this again."
    Abort
  ${EndIf}
FunctionEnd

Section
  SetOutPath "$INSTDIR\bim"
  File /r "${FILES}\*.*"
SectionEnd
