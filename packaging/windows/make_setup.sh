#!/bin/sh
# make_setup.sh <app folder or x64 .zip> <version> <output setup.exe> [licences folder]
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
if [ -n "$EXTRA" ]; then mkdir -p "$W/app/share/shilpi/licenses"; cp "$EXTRA"/* "$W/app/share/shilpi/licenses/"; fi
EXE=akriti.exe; OLD=
if [ -f "$W/app/bin/shilpi.exe" ]; then EXE=shilpi.exe; OLD=akriti.exe; fi
[ -f "$W/app/bin/$EXE" ] || { echo "no $EXE in $SRC"; exit 1; }
file "$W/app/bin/$EXE" | grep -q 'x86-64' || { echo "$EXE is not an x64 program"; exit 1; }
(cd "$W/app" && find . -mindepth 1 -type d | sed 's|^\./||' | sort) > "$W/dirs"
{
  echo 'SetOutPath "$INSTDIR"'
  (cd "$W/app" && find . -maxdepth 1 -type f | sed 's|^\./||' | sort) | while IFS= read -r f; do echo "File \"$W/app/$f\""; done
  while IFS= read -r d; do
    printf 'SetOutPath "$INSTDIR\\%s"\n' "$(printf '%s' "$d" | tr / '\\')"
    (cd "$W/app/$d" && find . -maxdepth 1 -type f | sed 's|^\./||' | sort) | while IFS= read -r f; do echo "File \"$W/app/$d/$f\""; done
  done < "$W/dirs"
} > "$W/files.nsh"
{
  (cd "$W/app" && find . -type f | sed 's|^\./||' | sort) | while IFS= read -r f; do printf 'Delete "$INSTDIR\\%s"\n' "$(printf '%s' "$f" | tr / '\\')"; done
  sort -r "$W/dirs" | while IFS= read -r d; do printf 'RMDir "$INSTDIR\\%s"\n' "$(printf '%s' "$d" | tr / '\\')"; done
} > "$W/unfiles.nsh"
cp "$HERE/shilpi.nsi" "$W/"
(cd "$W" && makensis -V2 -DVERSION="$VERSION" -DVERSION4="$VERSION.0" -DEXE="$EXE" ${OLD:+-DOLDEXE="$OLD"} -DOUT="$OUT" shilpi.nsi)
ls -l "$OUT"
