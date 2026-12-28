; Design Studio setup for 64-bit Windows 10 and 11. Built by make_setup.sh for x64 (Intel and
; AMD, ARCH_x64) or ARM64 (ARCH_arm64); the setup program itself is x64, which Windows 11
; on ARM runs as it is. make_setup.sh
; which passes VERSION, EXE, OUT and the generated file lists (files.nsh, unfiles.nsh).
; Installs for the current user only, so no administrator password is asked for.
;   setup.exe /S          install without windows      (exit 0 ok, 2 app still open, 3 wrong Windows)
;   setup.exe /S /D=C:\x  ... into another folder
;   setup.exe /NOBIM      leave BIM out, or take it out  (/BIM puts it back; neither: as last time)
;   setup.exe /UPDATE     used by Design Studio itself: asks only whether to have BIM, then opens Design Studio again
Unicode true
Target amd64-unicode
SetCompressor /SOLID lzma
ManifestDPIAware true

!include "MUI2.nsh"
!if /FileExists "design-studio.ico"
  !define MUI_ICON "design-studio.ico"
  !define MUI_UNICON "design-studio.ico"
!endif
!include "LogicLib.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"

!define APP "Design Studio"
!define PROGID "DesignStudio.Model"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP}"
; The program was called Shilpi before. A copy installed under that name is taken over (see TakeOverShilpi).
!define OLDAPP "Shilpi"
!define OLDUNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${OLDAPP}"
!define LIBKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\DesignStudioBIMLibrary"
!define OLDLIBKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\ShilpiBIMLibrary"

Name "${APP}"
OutFile "${OUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\${APP}"
InstallDirRegKey HKCU "Software\${APP}" "InstallDir"
BrandingText "${APP} ${VERSION}"

VIProductVersion "${VERSION4}"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Apache License 2.0"

Var Updating
Var OldDir   ; where Shilpi is installed; empty when it is not

; Every page but the choice of parts is skipped when the app updates itself, so that BIM can be
; unticked (or ticked again) then too.
!macro SkipWhenUpdating
  !define MUI_PAGE_CUSTOMFUNCTION_PRE SkipIfUpdating
!macroend
Function SkipIfUpdating
  ${If} $Updating == 1
    Abort
  ${EndIf}
FunctionEnd

!insertmacro SkipWhenUpdating
!insertmacro MUI_PAGE_WELCOME
!ifdef HAS_BIM
  !define MUI_COMPONENTSPAGE_NODESC
  !define MUI_COMPONENTSPAGE_TEXT_TOP "Tick BIM to have the BIM screen and Revit file opening; untick it to leave them out."
  !define MUI_PAGE_CUSTOMFUNCTION_SHOW ShowParts
!else
  !insertmacro SkipWhenUpdating
!endif
!insertmacro MUI_PAGE_COMPONENTS
!ifdef HAS_BIM
Function ShowParts
  ${If} $Updating == 1
    GetDlgItem $0 $HWNDPARENT 1
    SendMessage $0 ${WM_SETTEXT} 0 "STR:Update"
    GetDlgItem $0 $HWNDPARENT 3  ; Back: there is no page before this one in an update
    ShowWindow $0 0
  ${EndIf}
FunctionEnd
!endif
!insertmacro SkipWhenUpdating
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro SkipWhenUpdating
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\${EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Open ${APP}"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; A running program holds its file open for writing. Waits up to 30 s, then asks.
!macro WaitForClose un
Function ${un}IsOpen
  ; $0 in: a path under the folder $5. $1 out: 1 when it is in use.
  StrCpy $1 0
  ${If} ${FileExists} "$5\$0"
    ClearErrors
    FileOpen $2 "$5\$0" a
    ${If} ${Errors}
      StrCpy $1 1
    ${Else}
      FileClose $2
    ${EndIf}
  ${EndIf}
FunctionEnd
; $5 in: an installed folder. $4: counted up for every program in it that is open.
Function ${un}CountOpen
  StrCpy $0 "bin\${EXE}"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\shilpi.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\akriti.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\design-studio-mcp.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\shilpi-mcp.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\akriti-mcp.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\design-studio-cli.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\shilpi-cli.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\akriti-cli.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\design-studio-dwg.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\shilpi-dwg.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bin\akriti-dwg.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
  StrCpy $0 "bim\Lapin\Lapin.exe"
  Call ${un}IsOpen
  IntOp $4 $4 + $1
FunctionEnd
Function ${un}WaitForClose
  StrCpy $3 0
  again:
    StrCpy $4 0
    StrCpy $5 "$INSTDIR"
    Call ${un}CountOpen
    ${If} $OldDir != ""
    ${AndIf} $OldDir != $INSTDIR
      StrCpy $5 "$OldDir"
      Call ${un}CountOpen
    ${EndIf}
    ${If} $4 == 0
      Return
    ${EndIf}
    IntOp $3 $3 + 1
    ${If} $3 < 60
      Sleep 500
      Goto again
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "${APP} is still open. Save your work, close it, then press Retry.$\n$\n(If Claude is connected to ${APP}, close Claude too.)" /SD IDCANCEL IDRETRY retry
    SetErrorLevel 2
    Quit
  retry:
    StrCpy $3 0
    Goto again
FunctionEnd
!macroend
!insertmacro WaitForClose ""
!insertmacro WaitForClose "un."

; Shilpi's own files go (its uninstaller knows which), and so do its shortcuts and its entry in
; Settings. Settings and drawings stay. What the person put beside it is brought along where it
; is used (hand-added sheet templates, a BIM library), and otherwise left where it is.
Function TakeOverShilpi
  ${If} $OldDir == ""
    Return
  ${EndIf}
  ExecWait '"$OldDir\Uninstall.exe" /S /KEEP _?=$OldDir' $R1
  ${If} $R1 <> 0
    SetErrorLevel 2
    Abort "The Shilpi version could not be removed."
  ${EndIf}
  Delete "$OldDir\Uninstall.exe"
  ; Sheet templates put in by hand are read from the new folder name, wherever the program is.
  ${If} ${FileExists} "$OldDir\share\shilpi\templates\*.shtemplate"
    CreateDirectory "$INSTDIR\share\design-studio\templates"
    ClearErrors
    CopyFiles /SILENT "$OldDir\share\shilpi\templates\*.shtemplate" "$INSTDIR\share\design-studio\templates"
    ${IfNot} ${Errors}
      Delete "$OldDir\share\shilpi\templates\*.shtemplate"
    ${EndIf}
  ${EndIf}
  RMDir "$OldDir\share\shilpi\templates"
  RMDir "$OldDir\share\shilpi"
  ${If} $OldDir != $INSTDIR
    CreateDirectory "$INSTDIR"
    ${If} ${FileExists} "$OldDir\bim\Lapin\Lapin.exe"
!ifdef HAS_BIM
      RMDir /r "$OldDir\bim"   ; this setup carries its own
!else
      Rename "$OldDir\bim" "$INSTDIR\bim"
!endif
    ${EndIf}
    ${If} ${FileExists} "$OldDir\bim-library\*.*"
    ${AndIfNot} ${FileExists} "$INSTDIR\bim-library\*.*"
      ClearErrors
      Rename "$OldDir\bim-library" "$INSTDIR\bim-library"
      ${IfNot} ${Errors}
        ; The library's own uninstaller keeps working from the new folder; only its entry is moved on.
        ReadRegStr $R2 HKCU "${OLDLIBKEY}" "UninstallString"
        ${If} $R2 != ""
          WriteRegStr HKCU "${OLDLIBKEY}" "DisplayName" "${APP} BIM library"
          WriteRegStr HKCU "${OLDLIBKEY}" "Publisher" "${APP}"
          WriteRegStr HKCU "${OLDLIBKEY}" "UninstallString" '"$INSTDIR\bim-library\Uninstall.exe"'
        ${EndIf}
      ${EndIf}
    ${EndIf}
    RMDir "$OldDir\share"
    RMDir "$OldDir"   ; only when nothing of the person's is left in it
  ${EndIf}
  Delete "$SMPROGRAMS\${OLDAPP}.lnk"
  ; A desktop shortcut the person still has gets the new name, also on an update started by the app.
  ${If} ${FileExists} "$DESKTOP\${OLDAPP}.lnk"
    Delete "$DESKTOP\${OLDAPP}.lnk"
    SetOutPath "$INSTDIR\bin"
    CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\bin\${EXE}"
  ${EndIf}
  ReadRegStr $R2 HKCU "Software\Classes\.ish" ""
  ${If} $R2 == "${OLDAPP}.Model"
    DeleteRegKey HKCU "Software\Classes\.ish"
  ${EndIf}
  ReadRegStr $R2 HKCU "Software\Classes\.akr" ""
  ${If} $R2 == "${OLDAPP}.Model"
    DeleteRegKey HKCU "Software\Classes\.akr"
  ${EndIf}
  DeleteRegKey HKCU "Software\Classes\${OLDAPP}.Model"
  DeleteRegKey HKCU "${OLDUNKEY}"
  DeleteRegKey HKCU "Software\${OLDAPP}"
FunctionEnd

Section "${APP}" SecApp
  SectionIn RO
  Call WaitForClose
  Call TakeOverShilpi
  ; An earlier version is taken out first, so no old file is left behind. Only files
  ; that setup itself put there are removed; anything else in the folder stays.
  ${If} ${FileExists} "$INSTDIR\Uninstall.exe"
    ReadRegStr $R0 HKCU "Software\${APP}" "InstallDir"
    ${If} $R0 == $INSTDIR
      ExecWait '"$INSTDIR\Uninstall.exe" /S /KEEP _?=$INSTDIR' $R1
      ${If} $R1 <> 0
        SetErrorLevel 2
        Abort "The earlier version could not be removed."
      ${EndIf}
    ${EndIf}
  ${EndIf}
  !include "files.nsh"
!ifdef HAS_BIM
  ; BIM that was here goes first, whether a setup put it there or Design Studio downloaded it: the part
  ; below puts this version's in, and unticking it leaves none. Only a folder holding Lapin is taken.
  ${If} ${FileExists} "$INSTDIR\bim\Lapin\Lapin.exe"
    RMDir /r "$INSTDIR\bim"
  ${EndIf}
  ${If} ${FileExists} "$LOCALAPPDATA\Akriti\bim\Lapin\Lapin.exe"
    RMDir /r "$LOCALAPPDATA\Akriti\bim"
  ${EndIf}
  Delete "$INSTDIR\bin\design-studio-rvt.exe"
  WriteRegStr HKCU "Software\${APP}" "BIM" "0"
!endif
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "Software\${APP}" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\${APP}" "Version" "${VERSION}"
  WriteRegStr HKCU "${UNKEY}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNKEY}" "Publisher" "${APP}"
  WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\bin\${EXE}"
  WriteRegStr HKCU "${UNKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
  SetOutPath "$INSTDIR\bin"
  CreateShortcut "$SMPROGRAMS\${APP}.lnk" "$INSTDIR\bin\${EXE}"
  SetOutPath "$INSTDIR"
SectionEnd

!ifdef HAS_BIM
; Lapin, the BIM screen, and the reader that opens Revit files into it.
Section "BIM and Revit files" SecBim
  !include "bimfiles.nsh"
  SetOutPath "$INSTDIR"
  WriteRegStr HKCU "Software\${APP}" "BIM" "1"
SectionEnd
!endif

Section "Desktop shortcut" SecDesktop
  ; An update leaves the desktop as the person has it.
  ${If} $Updating == 0
    SetOutPath "$INSTDIR\bin"
    CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\bin\${EXE}"
    SetOutPath "$INSTDIR"
  ${EndIf}
SectionEnd

Section "Open .ish and .akr files with ${APP}" SecFiles
  WriteRegStr HKCU "Software\Classes\.ish" "" "${PROGID}"
  WriteRegStr HKCU "Software\Classes\.akr" "" "${PROGID}"
  WriteRegStr HKCU "Software\Classes\${PROGID}" "" "${APP} model"
  WriteRegStr HKCU "Software\Classes\${PROGID}\DefaultIcon" "" "$INSTDIR\bin\${EXE},0"
  WriteRegStr HKCU "Software\Classes\${PROGID}\shell\open\command" "" '"$INSTDIR\bin\${EXE}" "%1"'
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

Function .onInit
  StrCpy $Updating 0
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/UPDATE" $R1
  ${IfNot} ${Errors}
    StrCpy $Updating 1
    SetAutoClose true
  ${EndIf}
  ; Is Shilpi here? A folder the person chose for it is kept; the usual one takes the new name.
  StrCpy $OldDir ""
  ReadRegStr $R2 HKCU "Software\${OLDAPP}" "InstallDir"
  ${If} $R2 != ""
  ${AndIf} ${FileExists} "$R2\Uninstall.exe"
    StrCpy $OldDir $R2
    ReadRegStr $R3 HKCU "Software\${APP}" "InstallDir"
    ${If} $R3 == ""
    ${AndIf} $INSTDIR == "$LOCALAPPDATA\Programs\${APP}"
    ${AndIf} $OldDir != "$LOCALAPPDATA\Programs\${OLDAPP}"
      StrCpy $INSTDIR $OldDir
    ${EndIf}
  ${EndIf}
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "${APP} needs 64-bit Windows 10 or Windows 11." /SD IDOK
    SetErrorLevel 3
    Quit
  ${EndIf}
!ifdef ARCH_arm64
  ${IfNot} ${IsNativeARM64}
    MessageBox MB_OK|MB_ICONSTOP "This setup is for Windows PCs with an ARM processor, such as a Surface Pro 11. For an Intel or AMD PC use the other Design Studio setup." /SD IDOK
    SetErrorLevel 3
    Quit
  ${EndIf}
!endif
!ifdef HAS_BIM
  ; BIM is ticked unless it was left out last time, or /NOBIM says so.
  ReadRegStr $R2 HKCU "Software\${APP}" "BIM"
  ${If} $R2 == ""
    ReadRegStr $R2 HKCU "Software\${OLDAPP}" "BIM"
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/BIM" $R1
  ${IfNot} ${Errors}
    StrCpy $R2 "1"
  ${EndIf}
  ClearErrors
  ${GetOptions} $R0 "/NOBIM" $R1
  ${IfNot} ${Errors}
    StrCpy $R2 "0"
  ${EndIf}
  ${If} $R2 == "0"
    !insertmacro UnselectSection ${SecBim}
  ${EndIf}
  ${If} $Updating == 1  ; the shortcut and file types stay as they are: only BIM is asked about
    SectionSetText ${SecDesktop} ""
    SectionSetText ${SecFiles} ""
  ${EndIf}
!endif
FunctionEnd

; After every part, so that the size in Settings > Apps counts them all.
Section "-size"
  ${GetSize} "$INSTDIR" "/S=0K" $R0 $R1 $R2
  IntFmt $R0 "0x%08X" $R0
  WriteRegDWORD HKCU "${UNKEY}" "EstimatedSize" "$R0"
SectionEnd

; The Sketch screen draws with Microsoft's WebView2, part of Windows 11 and most
; Windows 10 PCs. Where it is missing the rest of the app still works.
!define WV2 "Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
Function CheckWebView2
  ${IfNot} ${FileExists} "$INSTDIR\bin\WebView2Loader.dll"
    Return
  ${EndIf}
  SetRegView 64
  ReadRegStr $R0 HKLM "SOFTWARE\WOW6432Node\${WV2}" "pv"
  SetRegView 32
  ${If} $R0 == ""
    ReadRegStr $R0 HKCU "Software\${WV2}" "pv"
  ${EndIf}
  ${If} $R0 == ""
  ${OrIf} $R0 == "0.0.0.0"
    WriteRegDWORD HKCU "Software\${APP}" "WebView2Missing" 1
    MessageBox MB_YESNO|MB_ICONINFORMATION "${APP} is installed. Its Sketch screen also needs Microsoft's free WebView2 Runtime, which this PC does not have.$\n$\nOpen Microsoft's download page now?" /SD IDNO IDNO done
    ExecShell "open" "https://developer.microsoft.com/microsoft-edge/webview2/"
  done:
  ${Else}
    DeleteRegValue HKCU "Software\${APP}" "WebView2Missing"
  ${EndIf}
FunctionEnd

Function .onInstSuccess
  ${If} $Updating == 0
    Call CheckWebView2
  ${EndIf}
  ${If} $Updating == 1
    Exec '"$INSTDIR\bin\${EXE}"'
  ${EndIf}
FunctionEnd

Section "Uninstall"
  Call un.WaitForClose
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/KEEP" $R1
  ; /KEEP: a newer setup is replacing this version, so shortcuts and links stay.
  ${If} ${Errors}
    Delete "$SMPROGRAMS\${APP}.lnk"
    Delete "$DESKTOP\${APP}.lnk"
    ReadRegStr $R2 HKCU "Software\Classes\.akr" ""
    ${If} $R2 == "${PROGID}"
      DeleteRegKey HKCU "Software\Classes\.akr"
    ${EndIf}
    ReadRegStr $R2 HKCU "Software\Classes\.ish" ""
    ${If} $R2 == "${PROGID}"
      DeleteRegKey HKCU "Software\Classes\.ish"
    ${EndIf}
    DeleteRegKey HKCU "Software\Classes\${PROGID}"
    ; The BIM add-on, put in by its own setup or downloaded.
    RMDir /r "$INSTDIR\bim"
    RMDir /r "$LOCALAPPDATA\Akriti\bim"
    ; The BIM library, likewise.
    RMDir /r "$INSTDIR\bim-library"
    RMDir /r "$LOCALAPPDATA\Akriti\bim-library"
    DeleteRegKey HKCU "${LIBKEY}"
    DeleteRegKey HKCU "${OLDLIBKEY}"
    DeleteRegKey HKCU "${UNKEY}"
    DeleteRegKey HKCU "Software\${APP}"
    ; Downloaded updates go; settings and drawings stay.
    Delete "$LOCALAPPDATA\Akriti\updates\Design-Studio-Setup-*.exe"
    Delete "$LOCALAPPDATA\Akriti\updates\Shilpi-Setup-*.exe"
    RMDir "$LOCALAPPDATA\Akriti\updates"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ${EndIf}
  !include "unfiles.nsh"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
