#!/bin/sh
# release_setup.sh <cmake build dir> <latest x64 zip> <version> <output dir> [web address of the folder]
# Makes Design-Studio-Setup-<version>.exe and latest.json, the list the app reads to find updates.
# The build dir is a configured Windows x64 build of this source. The zip supplies the parts
# built elsewhere (the DWG helper, the Grasshopper link, the Claude bundle, their licences).
# Put the version and the address into the build first:
#   cmake <build dir> -DAKRITI_APP_VERSION=<version> -DAKRITI_UPDATE_URL=<address>/latest.json
set -eu
B=$(realpath "$1") ZIP=$(realpath "$2") VERSION=$3 OUT=$(realpath -m "$4") BASE=${5:-}
HERE=$(dirname "$(realpath "$0")")
grep -q "^AKRITI_APP_VERSION:.*=$VERSION\$" "$B/CMakeCache.txt" || { echo "the build is not version $VERSION; set -DAKRITI_APP_VERSION=$VERSION"; exit 1; }
ninja -C "$B" >"$B/release.log" 2>&1 || { grep -E "error|FAILED" "$B/release.log" | head; exit 1; }
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
cmake --install "$B" --prefix "$W/app" >/dev/null
rm -rf "$W/app/include" "$W/app/lib"
unzip -q "$ZIP" -d "$W/zip"
Z=$(echo "$W"/zip/*)
for f in bin/design-studio-dwg.exe share/design-studio/grasshopper bin/*.mcpb bin/design-studio-mcp.exe bin/design-studio-cli.exe; do
  for s in "$Z"/$f; do
    [ -e "$s" ] || continue
    d="$W/app/${s#"$Z"/}"; [ -e "$d" ] || { mkdir -p "$(dirname "$d")"; cp -r "$s" "$d"; }
  done
done
python3 -I "$HERE/prune_dlls.py" "$W/app/bin"
for f in "$W"/app/bin/*.exe "$W"/app/bin/libTK*.dll "$W"/app/bin/libstdc++-6.dll; do
  case $f in *design-studio-dwg.exe) ;; *) x86_64-w64-mingw32-strip --strip-unneeded "$f" ;; esac
done
git -C "$HERE" rev-parse --short HEAD > "$W/app/share/design-studio/commit.txt"
# The licence texts that travel with a binary.
L="$W/licenses"; mkdir -p "$L"
cp "$Z"/share/design-studio/licenses/* "$L/"
D="$B/_deps"
cp "$D/imgui-src/LICENSE.txt" "$L/DearImGui-LICENSE.txt"
cp "$D/glfw-src/LICENSE.md" "$L/GLFW-LICENSE.md"
cp "$D/nlohmann_json-src/LICENSE.MIT" "$L/nlohmann-json-LICENSE.MIT"
cp "$D/opennurbs-src/LICENSE" "$L/openNURBS-LICENSE.txt"
cp "$D/stb-src/LICENSE" "$L/stb-LICENSE.txt"
cp /usr/share/doc/gcc-mingw-w64-base/copyright "$L/GCC-runtime-copyright.txt"
cp /usr/share/doc/mingw-w64-x86-64-dev/copyright "$L/mingw-w64-runtime-copyright.txt"
if [ -n "${WGPU_LICENSE:-}" ]; then cp "$WGPU_LICENSE" "$L/wgpu-native-LICENSE.MIT"; else echo "note: set WGPU_LICENSE to the wgpu-native LICENSE.MIT"; exit 1; fi
mkdir -p "$OUT"
sh "$HERE/make_setup.sh" "$W/app" "$VERSION" "$OUT/Design-Studio-Setup-$VERSION.exe" "$L"
[ -z "$BASE" ] || printf '{\n  "version": "%s",\n  "url": "%s/Design-Studio-Setup-%s.exe",\n  "sha256": "%s",\n  "size": %s,\n  "notes": "%s"\n}\n' \
  "$VERSION" "${BASE%/}" "$VERSION" "$(sha256sum "$OUT/Design-Studio-Setup-$VERSION.exe" | cut -d' ' -f1)" \
  "$(stat -c %s "$OUT/Design-Studio-Setup-$VERSION.exe")" "$(printf %s "${NOTES:-}" | tr -d '\n\r' | sed 's/["\\]/\\&/g')" > "$OUT/latest.json"
