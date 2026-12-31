#!/bin/bash
# Build one Windows release on Linux: the test zip, the setup.exe and the update list.
#
#   OCCT_DIR=$HOME/occt8-win tools/release/release.sh x64   [output dir]
#   LLVM_MINGW_ROOT=/opt/llvm-mingw-... OCCT_DIR=.../occt-install WGPU_DIR=.../wgpu-native-woa \
#       tools/release/release.sh arm64 [output dir]
#
# Get the pieces with tools/release/build_occt_x64.sh (x64) or tools/build_windows_arm64.sh (arm64).
# Needs: cmake, ninja, zip, nsis, python3, the .NET 8 SDK (DWG helper and Grasshopper plug-in),
# and for x64 g++-mingw-w64-x86-64-posix.
# A release carries BIM, which the setup lets the person leave out. Set both of these for that:
#   BIM_ADDON_ZIP  Design-Studio-BIM-win-x64.zip from a "BIM add-on" run (Lapin)
#   RVT_DIR        the Revit reader for this kind: design-studio-rvt.exe and a licenses/ folder
# OMIT_SIZE=1 leaves the size out of the update list: copies up to 0.5.1 refuse a list with a size
# past 128 MB without showing its note.
# Nothing is uploaded anywhere. docs/handover/BUILD_AND_RELEASE.md says how a release is published.
set -euo pipefail
kind=${1:?x64 or arm64}
SRC=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(realpath -m "${2:-$SRC/out}")
WORK=${WORK:-$SRC/build/release}
B=$WORK/$kind; W=$WORK/pack-$kind
VERSION=$(sed -n '/^project(/,/)/s/^ *VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
# Where installed copies look for updates. Set UPDATE_URL_BASE to another repository's
# .../releases, or to an empty string for a build with no update check.
BASE=${UPDATE_URL_BASE-https://github.com/namsambrave98-cpu/shilpi-releases/releases}
: "${OCCT_DIR:?set OCCT_DIR to the installed Windows OpenCASCADE 8.0.0}"
command -v dotnet >/dev/null || { echo "the .NET 8 SDK is needed for the DWG helper"; exit 1; }

opts=(-DCMAKE_BUILD_TYPE=Release -DAKRITI_BUILD_PYTHON=OFF -DAKRITI_BUILD_TESTS=ON
      -DAKRITI_APP_VERSION="$VERSION" -DOpenCASCADE_DIR="$OCCT_DIR/cmake" -DAKRITI_TEST_LABEL="${TEST_LABEL:-}")
case $kind in
  x64)
    list=latest.json; setup=Design-Studio-Setup-$VERSION-Intel-AMD.exe; rid=win-x64
    STRIP=x86_64-w64-mingw32-strip; OBJDUMP=x86_64-w64-mingw32-objdump
    opts+=(-DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/mingw-w64-x86_64.cmake") ;;
  arm64)
    : "${LLVM_MINGW_ROOT:?}" "${WGPU_DIR:?}"
    list=latest-surface.json; setup=Design-Studio-Setup-$VERSION-Surface.exe; rid=win-arm64
    STRIP=$LLVM_MINGW_ROOT/bin/llvm-strip; OBJDUMP=$LLVM_MINGW_ROOT/bin/llvm-objdump
    opts+=(-DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/llvm-mingw-aarch64.cmake"
           -DLLVM_MINGW_ROOT="$LLVM_MINGW_ROOT" -DAKRITI_WGPU_DIR="$WGPU_DIR") ;;
  *) echo "x64 or arm64"; exit 1 ;;
esac
url=""; [ -z "$BASE" ] || url=$BASE/latest/download/$list
opts+=(-DAKRITI_UPDATE_URL="$url")

cmake -S "$SRC" -B "$B" -G Ninja "${opts[@]}"
ninja -C "$B" -k 0   # goes on past a failure, so that one run shows them all

rm -rf "$W"; A="$W/Design Studio"; L=$A/share/design-studio/licenses
cmake --install "$B" --prefix "$A" >/dev/null
rm -rf "$A/include" "$A/lib"
mkdir -p "$WORK/tests-$kind" "$L" "$A/share/design-studio/grasshopper"
cp "$B"/bin/*tests*.exe "$WORK/tests-$kind/" 2>/dev/null || true
rm -f "$A"/bin/*tests*.exe

# DWG helper: one file that needs no .NET on the PC. Never strip it.
dotnet publish "$SRC/tools/dwg" -c Release -r $rid --self-contained -p:PublishSingleFile=true \
  -p:PublishTrimmed=true -p:EnableCompressionInSingleFile=true -o "$WORK/dwg-$kind"
# Grasshopper plug-in (any processor).
dotnet build "$SRC/tools/grasshopper/AkritiLink" -c Release -o "$WORK/gha"
cp "$WORK/gha/AkritiLink.gha" "$A/share/design-studio/grasshopper/"

cp "$SRC"/packaging/windows/licenses/* "$L/"
mkdir -p "$L/steel-section-tables" && cp "$SRC"/library/steel/*GPL-*.txt "$L/steel-section-tables/"   # their data is in the program
cp "$OCCT_DIR/LICENSE_LGPL_21.txt" "$OCCT_DIR/OCCT_LGPL_EXCEPTION.txt" "$L/"
D=$B/_deps
cp "$D/imgui-src/LICENSE.txt" "$L/DearImGui-LICENSE.txt"
cp "$D/glfw-src/LICENSE.md" "$L/GLFW-LICENSE.md"
cp "$D/nlohmann_json-src/LICENSE.MIT" "$L/nlohmann-json-LICENSE.MIT"
cp "$D/opennurbs-src/LICENSE" "$L/openNURBS-LICENSE.txt"
cp "$D/stb-src/LICENSE" "$L/stb-LICENSE.txt"
cp "$D/quickjs-src/LICENSE" "$L/quickjs-ng-LICENSE.txt"
if [ $kind = x64 ]; then
  cp /usr/share/doc/gcc-mingw-w64-base/copyright "$L/GCC-runtime-copyright.txt"
  cp /usr/share/doc/mingw-w64-x86-64-dev/copyright "$L/mingw-w64-runtime-copyright.txt"
  WL=$(find "$B" -name 'LICENSE.MIT' -path '*wgpu*' | head -1)
  [ -z "$WL" ] || cp "$WL" "$L/wgpu-native-LICENSE.MIT"
else
  cp "$LLVM_MINGW_ROOT/LICENSE.TXT" "$L/llvm-mingw-LICENSE.TXT"
  [ ! -f "$WGPU_DIR/LICENSE.MIT" ] || cp "$WGPU_DIR/LICENSE.MIT" "$L/wgpu-native-LICENSE.MIT"
  cp "$LLVM_MINGW_ROOT/aarch64-w64-mingw32/bin/libwinpthread-1.dll" "$A/bin/"
fi

python3 -I "$SRC/packaging/windows/prune_dlls.py" "$A/bin" "$OBJDUMP"
for f in "$A"/bin/*.exe "$A"/bin/libTK*.dll "$A"/bin/libstdc++-6.dll; do
  [ -f "$f" ] && $STRIP --strip-unneeded "$f"
done
cp "$WORK/dwg-$kind/akriti-dwg.exe" "$A/bin/design-studio-dwg.exe"
if [ -n "${BIM_ADDON_ZIP:-}" ]; then
  : "${RVT_DIR:?set RVT_DIR to the Revit reader built for this kind}"
  mkdir "$A/bim"
  # Not unzip: it leaves out the engine's modules (see unpack_addon.py, which also checks they are there).
  python3 -I "$SRC/tools/release/unpack_addon.py" "$BIM_ADDON_ZIP" "$A/bim"
  test -f "$A/bim/Lapin/Lapin.exe"
  cp "$RVT_DIR/design-studio-rvt.exe" "$A/bin/"
  cp -r "$RVT_DIR/licenses" "$L/design-studio-rvt"
  cp "$SRC/tools/rvt/NOTICE" "$SRC/tools/rvt/LICENSE-APACHE-2.0" "$L/design-studio-rvt/"
fi
note=README-Windows.txt; [ $kind = x64 ] || note=README-Windows-ARM64.txt
cp "$SRC/packaging/windows/zip/$note" "$A/"
git -C "$SRC" rev-parse --short HEAD > "$A/share/design-studio/commit.txt"

mkdir -p "$OUT"; zip=$OUT/Design-Studio-windows-$kind.zip
rm -f "$zip"; (cd "$W" && zip -qr6 "$zip" "Design Studio")
sh "$SRC/packaging/windows/make_setup.sh" "$zip" "$VERSION" "$OUT/$setup"
if [ -n "$BASE" ]; then
  size="\"size\": $(stat -c %s "$OUT/$setup"),"; [ -z "${OMIT_SIZE:-}" ] || size=
  printf '{\n  "version": "%s",\n  "url": "%s/download/v%s/%s",\n  "sha256": "%s",\n  %s\n  "notes": "%s"\n}\n' \
    "$VERSION" "$BASE" "$VERSION" "$setup" "$(sha256sum "$OUT/$setup" | cut -d' ' -f1)" "$size" \
    "$(printf %s "${NOTES:-}" | tr -d '\n\r' | sed 's/["\\]/\\&/g')" > "$OUT/$list"
fi
(cd "$OUT" && sha256sum Design-Studio-windows-*.zip > SHA256SUMS.txt)
echo "done: $OUT"
