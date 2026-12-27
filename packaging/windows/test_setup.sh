#!/bin/bash
# Install, upgrade and uninstall tests for the Shilpi setup, run in Wine on Linux.
#   test_setup.sh <app folder or x64 zip>
# Needs: nsis, wine, wine32 (for nothing but Wine's own parts), xvfb.
# This proves the setup's own logic. It does not replace a run on real Windows: Wine
# cannot compile the Direct3D shaders, so drawing is tried through Vulkan only.
set -u
# Wine gets a small, clean environment: some variables of a build machine make it crash.
[ -n "${SETUP_TEST_CLEAN:-}" ] || exec env -i SETUP_TEST_CLEAN=1 HOME="$HOME" PATH=/usr/bin:/bin USER="$(whoami)" LANG=C.UTF-8 AKRITI_GRAPHICS=vulkan DISPLAY="${DISPLAY:-:99}" bash "$0" "$@"
SRC=$(realpath "$1")
HERE=$(dirname "$(realpath "$0")")
T=$(mktemp -d /tmp/setup-test.XXXXXX)
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" DISPLAY=${DISPLAY:-:99}
pgrep -f "Xvfb $DISPLAY" >/dev/null || { Xvfb "$DISPLAY" -screen 0 1600x960x24 >/dev/null 2>&1 & sleep 2; }
PASS=0 FAIL=0
ok()   { PASS=$((PASS+1)); echo "  pass  $1"; }
bad()  { FAIL=$((FAIL+1)); echo "  FAIL  $1"; }
check() { local name=$1; shift; if "$@" >/dev/null 2>&1; then ok "$name"; else bad "$name"; fi; }
reg()  { wine reg query "$1" /v "$2" 2>/dev/null | tr -d '\r' | awk -v v="$2" '$1==v{ $1="";$2=""; sub(/^  */,""); print }'; }
wait_gone() { for _ in $(seq 60); do [ -e "$1" ] || return 0; sleep 0.5; done; return 1; }

# Two versions: the old one carries an extra file that the new one must remove.
mkdir -p "$T/old"
case $SRC in *.zip) unzip -q "$SRC" -d "$T/zip"; cp -r "$T"/zip/*/. "$T/old/" ;; *) cp -r "$SRC"/. "$T/old/" ;; esac
# BIM has a test of its own (test_bim_part.sh): without it, an update asks nothing and these run as before.
rm -rf "$T/old/bim" "$T/old/bin/shilpi-rvt.exe"
S=share/akriti; [ -d "$T/old/share/shilpi" ] && S=share/shilpi
EXE=akriti.exe CLI=akriti-cli.exe; [ -f "$T/old/bin/shilpi.exe" ] && EXE=shilpi.exe CLI=shilpi-cli.exe
mkdir -p "$T/new"; cp -r "$T/old/." "$T/new/"
echo gone-in-next-version > "$T/old/$S/only in 0.1.txt"
sh "$HERE/make_setup.sh" "$T/old" 0.1.0 "$T/old.exe" >/dev/null || exit 1
sh "$HERE/make_setup.sh" "$T/new" 0.2.0 "$T/new.exe" >/dev/null || exit 1

wineboot -i >/dev/null 2>&1; wineserver -w
U=$WINEPREFIX/drive_c/users/$(whoami)
INST="$U/AppData/Local/Programs/Shilpi"
UNK='HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Shilpi'
MENU="$U/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Shilpi.lnk"
DESK="$U/Desktop/Shilpi.lnk"; [ -d "$U/Desktop" ] || mkdir -p "$U/Desktop"

echo "Clean install (silent)"
wine "$T/old.exe" /S; rc=$?; wineserver -w
check "setup ends with code 0 (was $rc)" [ $rc -eq 0 ]
n=0; missing=0
while IFS= read -r f; do n=$((n+1)); cmp -s "$T/old/$f" "$INST/$f" || { [[ $f == README* || $f == FEEDBACK* ]] || { missing=$((missing+1)); echo "        differs: $f"; }; }; done < <(cd "$T/old" && find . -type f | sed 's|^\./||')
check "all $n files installed unchanged" [ $missing -eq 0 ]
check "uninstaller written" [ -f "$INST/Uninstall.exe" ]
check "Start menu shortcut" [ -f "$MENU" ]
check "desktop shortcut" [ -f "$DESK" ]
check "listed in Settings > Apps as 0.1.0" [ "$(reg "$UNK" DisplayVersion)" = 0.1.0 ]
check ".ish files open with Shilpi" bash -c "wine reg query 'HKCU\\Software\\Classes\\.ish' /ve 2>/dev/null | grep -q Shilpi.Model"
check ".akr files open with Shilpi" bash -c "wine reg query 'HKCU\\Software\\Classes\\.akr' /ve 2>/dev/null | grep -q Shilpi.Model"

echo "Installed program runs"
( cd "$INST/bin" && timeout 300 wine $CLI run ../$S/examples/cabinet.txt -o "$T/cabinet.3dm" >"$T/cli.log" 2>&1 ); wineserver -w
check "command line builds the example cabinet as .3dm" [ -s "$T/cabinet.3dm" ]
( cd "$INST/bin" && AKRITI_SCREENSHOT_FRAMES=20 WINEDLLOVERRIDES="mscoree,mshtml=" timeout 600 wine $EXE >"$T/gui.log" 2>&1 ); rc=$?; wineserver -w
check "window opens, draws 20 frames and closes (code $rc)" [ $rc -eq 0 ]
check "no graphics errors while drawing" bash -c "! grep -q 'gpu error' '$T/gui.log'"

echo "PC without Microsoft's WebView2 (needed only by the Sketch screen)"
if [ -f "$INST/bin/WebView2Loader.dll" ]; then had=real; else had=; fi
mkdir -p "$T/wv/bin"; cp -r "$T/old/." "$T/wv/"; [ -n "$had" ] || echo stand-in > "$T/wv/bin/WebView2Loader.dll"
sh "$HERE/make_setup.sh" "$T/wv" 0.1.0 "$T/wv.exe" >/dev/null || exit 1
KEY='HKCU\Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
wine reg delete "$KEY" /f >/dev/null 2>&1
wine "$T/wv.exe" /S; rc=$?; wineserver -w
check "setup still succeeds (code $rc)" [ $rc -eq 0 ]
check "notes that WebView2 is missing" [ "$(reg 'HKCU\Software\Shilpi' WebView2Missing)" = 0x1 ]
wine reg add "$KEY" /v pv /d 130.0.0.0 /f >/dev/null 2>&1; wineserver -w
wine "$T/wv.exe" /S; wineserver -w
check "no note once WebView2 is there" [ -z "$(reg 'HKCU\Software\Shilpi' WebView2Missing)" ]
wine "$T/old.exe" /S; wineserver -w

echo "Upgrade 0.1.0 to 0.2.0"
mkdir -p "$U/AppData/Local/Akriti"; echo mine > "$U/AppData/Local/Akriti/keep-me.txt"
echo my-drawing > "$INST/my drawing.akr"
rm -f "$DESK"
wine "$T/new.exe" /S; rc=$?; wineserver -w
check "setup ends with code 0 (was $rc)" [ $rc -eq 0 ]
check "version is now 0.2.0" [ "$(reg "$UNK" DisplayVersion)" = 0.2.0 ]
check "file dropped by the new version is gone" [ ! -e "$INST/$S/only in 0.1.txt" ]
check "a file the person put in the folder stays" [ -f "$INST/my drawing.akr" ]
check "settings stay" [ -f "$U/AppData/Local/Akriti/keep-me.txt" ]
check "program still there" [ -f "$INST/bin/$EXE" ]

echo "Setup while Shilpi is open"
( cd "$INST/bin" && exec wine $EXE >"$T/open.log" 2>&1 ) &
for _ in $(seq 120); do pgrep -f "$EXE" >/dev/null && break; sleep 1; done; sleep 20
before=$(stat -c %Y "$INST/Uninstall.exe")
sleep 1
timeout 120 wine "$T/old.exe" /S; rc=$?
check "silent setup refuses with code 2 (was $rc)" [ $rc -eq 2 ]
check "nothing was changed" [ "$(reg "$UNK" DisplayVersion)" = 0.2.0 -a "$(stat -c %Y "$INST/Uninstall.exe")" = "$before" ]
wineserver -k; wineserver -w

echo "Update started by the app (/UPDATE)"
rm -f "$DESK"
( timeout 600 wine "$T/old.exe" /UPDATE >"$T/update.log" 2>&1 ) &
for _ in $(seq 120); do sleep 1; pgrep -f "bin.$EXE" >/dev/null && break; done
check "installs without questions" [ "$(reg "$UNK" DisplayVersion)" = 0.1.0 ]
check "opens Shilpi again when done" pgrep -f "bin.$EXE"
check "does not put back a desktop shortcut the person removed" [ ! -e "$DESK" ]
wineserver -k; wineserver -w

echo "Uninstall (silent)"
wine "$INST/Uninstall.exe" /S; wait_gone "$INST/bin"; sleep 3; wineserver -w
check "program files removed" [ ! -e "$INST/bin" -a ! -e "$INST/share" -a ! -e "$INST/Uninstall.exe" ]
check "Start menu shortcut removed" [ ! -e "$MENU" ]
check "Apps entry removed" bash -c "! wine reg query '$UNK' >/dev/null 2>&1"
check ".akr link removed" bash -c "! wine reg query 'HKCU\\Software\\Classes\\Shilpi.Model' >/dev/null 2>&1"
check "a file the person put in the folder stays" [ -f "$INST/my drawing.akr" ]
check "settings stay" [ -f "$U/AppData/Local/Akriti/keep-me.txt" ]

echo "Folder chosen with /D (spaces in the name)"
wine cmd /c "Z:$(echo "$T/new.exe" | tr / '\\') /S /D=C:\\Other folder\\Shilpi" >/dev/null 2>&1; wineserver -w
D="$WINEPREFIX/drive_c/Other folder/Shilpi"
check "installs into the chosen folder" [ -f "$D/bin/$EXE" ]
wine "$D/Uninstall.exe" /S; wait_gone "$D/bin"; wineserver -w
check "uninstalls from there" [ ! -e "$D/bin" ]

echo "Folder with spaces and non-English letters"
wine reg add 'HKCU\Software\Shilpi' /v InstallDir /d 'C:\Test folder ಶಿಲ್ಪಿ\Shilpi' /f >/dev/null 2>&1; wineserver -w
wine "$T/new.exe" /S; rc=$?; wineserver -w
D="$WINEPREFIX/drive_c/Test folder ಶಿಲ್ಪಿ/Shilpi"
check "installs there (code $rc)" [ -f "$D/bin/$EXE" ]
( cd "$D/bin" && AKRITI_SCREENSHOT_FRAMES=10 timeout 600 wine $EXE >"$T/gui2.log" 2>&1 ); rc=$?; wineserver -w
check "runs from there (code $rc)" [ $rc -eq 0 ]
wine "$D/Uninstall.exe" /S; wait_gone "$D/bin"; wineserver -w
check "uninstalls from there" [ ! -e "$D/bin" ]

echo
echo "$PASS passed, $FAIL failed   (logs in $T)"
[ $FAIL -eq 0 ]
