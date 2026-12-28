#!/bin/bash
# The BIM tick of a setup, tried in Wine: in, left out, remembered, put back.
#   test_bim_part.sh <setup.exe> [an older setup to install first ...]
# Needs: wine (x64). It proves the setup's own logic, not a run on real Windows.
set -u
[ -n "${SETUP_TEST_CLEAN:-}" ] || exec env -i SETUP_TEST_CLEAN=1 HOME="$HOME" PATH=/usr/bin:/bin USER="$(whoami)" LANG=C.UTF-8 DISPLAY="${DISPLAY:-}" bash "$0" "$@"
NEW=$(realpath "$1"); shift
T=$(mktemp -d /tmp/bim-test.XXXXXX)
export WINEPREFIX=$T/prefix WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
PASS=0 FAIL=0
check() { local name=$1; shift; if "$@" >/dev/null 2>&1; then PASS=$((PASS+1)); echo "  pass  $name"; else FAIL=$((FAIL+1)); echo "  FAIL  $name"; fi; }
wineboot -i >/dev/null 2>&1; wineserver -w
U=$WINEPREFIX/drive_c/users/$(whoami)
INST="$U/AppData/Local/Programs/Design Studio"
LAPIN="$INST/bim/Lapin/Lapin.exe" RVT="$INST/bin/design-studio-rvt.exe" GOT="$U/AppData/Local/Akriti/bim/Lapin"
chosen() { wine reg query 'HKCU\Software\Design Studio' /v BIM 2>/dev/null | tr -d '\r' | awk '$1=="BIM"{print $3}'; }
run() { wine "$NEW" "$@"; local rc=$?; wineserver -w; return $rc; }
gone() { for _ in $(seq 60); do [ -e "$1" ] || return 0; sleep 0.5; done; return 1; }

for old in "$@"; do
  echo "Over $(basename "$old")"
  wine "$(realpath "$old")" /S; wineserver -w
  mkdir -p "$GOT"; echo stand-in > "$GOT/Lapin.exe"
  check "setup ends with code 0" run /S
  check "BIM is in" [ -f "$LAPIN" ]
  check "the Revit reader is in" [ -f "$RVT" ]
  check "an older copy under the name Shilpi was taken over" [ ! -e "$U/AppData/Local/Programs/Shilpi/bin" ]
  check "a copy of BIM that Design Studio had downloaded is gone" [ ! -e "$GOT" ]
  wine "$INST/Uninstall.exe" /S; gone "$INST/bin"; sleep 2; wineserver -w
done

echo "Clean install"
check "setup ends with code 0" run /S
check "BIM is in" [ -f "$LAPIN" ]
# 0.5.1 and 0.6.0 went out without these: every wall and floor command was unknown.
check "BIM's wall and floor commands are in" [ -f "${LAPIN%/*}/resources/modules/architecture/Lapin.Architecture.dll" ]
check "BIM's Python package is in" [ -f "${LAPIN%/*}/resources/python/lapinbim/__init__.py" ]
check "the Revit reader is in" [ -f "$RVT" ]
check "the choice is remembered as in" [ "$(chosen)" = 1 ]
echo "Left out (/NOBIM)"
check "setup ends with code 0" run /S /NOBIM
check "BIM is gone" [ ! -e "$INST/bim" ]
check "the Revit reader is gone" [ ! -e "$RVT" ]
check "Design Studio is still there" [ -f "$INST/bin/design-studio.exe" ]
check "the choice is remembered as out" [ "$(chosen)" = 0 ]
echo "Set up again, nothing said"
check "setup ends with code 0" run /S
check "BIM stays out" [ ! -e "$INST/bim" ]
echo "Put back (/BIM)"
check "setup ends with code 0" run /S /BIM
check "BIM is in" [ -f "$LAPIN" ]
check "the Revit reader is in" [ -f "$RVT" ]
echo "Uninstall"
wine "$INST/Uninstall.exe" /S; gone "$INST/bin"; sleep 3; wineserver -w
check "program and BIM removed" [ ! -e "$INST/bin" -a ! -e "$INST/bim" ]
echo "$PASS passed, $FAIL failed"
[ $FAIL -eq 0 ]
