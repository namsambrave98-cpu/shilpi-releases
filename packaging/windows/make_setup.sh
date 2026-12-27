#!/bin/sh
# make_setup.sh <app folder or Windows .zip> <version> <output setup.exe> [licences folder]
# A bim/ folder in it (Lapin), with bin/shilpi-rvt.exe, becomes the part of the setup that can be unticked.
# Works for both Windows builds: x64 (Intel and AMD) and ARM64 (Surface Pro 11 and the like).
# The app folder holds bin/ and share/, as `cmake --install` or the test zip lays it out.
# Needs: nsis, unzip.
set -eu
SRC=$1 VERSION=$2 OUT=$(realpath -m "$3") EXTRA=${4:-}
HERE=$(dirname "$(realpath "$0")"); mkdir -p "$(dirname "$OUT")"
echo "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || { echo "version must look like 0.2.0"; exit 1; }
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir "$W/app"
case $SRC in
  *.zip) unzip -q "$SRC" -d "$W/zip"; cp -r "$W"/zip/*/. "$W/app/" ;;
  *) cp -r "$SRC"/. "$W/app/" ;;
esac
# The zip's own note tells people to unzip; it does not apply to an installed copy.
rm -f "$W"/app/README-Windows*.txt
cp "$HERE/README.txt" "$W/app/README.txt"
cp "$HERE/FEEDBACK.txt" "$W/app/FEEDBACK.txt"
S=share/akriti; [ -d "$W/app/share/shilpi" ] && S=share/shilpi
if [ -n "$EXTRA" ]; then mkdir -p "$W/app/$S/licenses"; cp "$EXTRA"/* "$W/app/$S/licenses/"; fi
EXE=akriti.exe; OLD=
if [ -f "$W/app/bin/shilpi.exe" ]; then EXE=shilpi.exe; OLD=akriti.exe; fi
[ -f "$W/app/bin/$EXE" ] || { echo "no $EXE in $SRC"; exit 1; }
case $(file -b "$W/app/bin/$EXE") in
  *x86-64*) ARCH=x64 ;;
  *Aarch64*|*ARM64*) ARCH=arm64 ;;
  *) echo "$EXE is neither an x64 nor an ARM64 program"; exit 1 ;;
esac
(cd "$W/app" && find . -mindepth 1 -type d | sed 's|^\./||' | sort) > "$W/dirs"
# The lines that install one folder's own files.
folder() {
  printf 'SetOutPath "$INSTDIR\\%s"\n' "$(printf '%s' "$1" | tr / '\\')"
  (cd "$W/app/$1" && find . -maxdepth 1 -type f ! -name shilpi-rvt.exe | sed 's|^\./||' | sort) | while IFS= read -r f; do echo "File \"$W/app/$1/$f\""; done
}
{
  echo 'SetOutPath "$INSTDIR"'
  (cd "$W/app" && find . -maxdepth 1 -type f | sed 's|^\./||' | sort) | while IFS= read -r f; do echo "File \"$W/app/$f\""; done
  grep -Ev '^bim(/|$)' "$W/dirs" | while IFS= read -r d; do folder "$d"; done
} > "$W/files.nsh"
BIM=
if [ -f "$W/app/bim/Lapin/Lapin.exe" ]; then
  BIM=1
  {
    if [ -f "$W/app/bin/shilpi-rvt.exe" ]; then printf 'SetOutPath "$INSTDIR\\bin"\nFile "%s"\n' "$W/app/bin/shilpi-rvt.exe"; fi
    grep -E '^bim(/|$)' "$W/dirs" | while IFS= read -r d; do folder "$d"; done
  } > "$W/bimfiles.nsh"
fi
{
  (cd "$W/app" && find . -type f | sed 's|^\./||' | grep -v '^bim/' | sort) | while IFS= read -r f; do printf 'Delete "$INSTDIR\\%s"\n' "$(printf '%s' "$f" | tr / '\\')"; done
  sort -r "$W/dirs" | while IFS= read -r d; do printf 'RMDir "$INSTDIR\\%s"\n' "$(printf '%s' "$d" | tr / '\\')"; done
} > "$W/unfiles.nsh"
cp "$HERE/shilpi.nsi" "$W/"
# The icon, where the builder has it: it is not kept in the public source.
[ ! -f "$HERE/../../app/win/shilpi.ico" ] || cp "$HERE/../../app/win/shilpi.ico" "$W/"
(cd "$W" && makensis -V2 -DARCH_$ARCH ${BIM:+-DHAS_BIM} -DVERSION="$VERSION" -DVERSION4="$VERSION.0" -DEXE="$EXE" ${OLD:+-DOLDEXE="$OLD"} -DOUT="$OUT" shilpi.nsi)
ls -l "$OUT"
