#!/bin/bash
# Put a finished macOS build into Design Studio.app and a disk image. Run on a Mac, after
#   cmake --preset macos-arm64 && cmake --build --preset macos-arm64
# Needs the .NET 8 SDK for the DWG helper. Nothing is uploaded anywhere.
#
#   packaging/macos/make_dmg.sh [build dir] [output dir]
#
# The app is signed "ad hoc" (no Apple Developer account), so macOS asks the person to
# allow it the first time: see "How to open.txt" in the image.
set -euo pipefail
SRC=$(cd "$(dirname "$0")/../.." && pwd)
B=$(cd "${1:-$SRC/build/macos-arm64}" && pwd)
mkdir -p "${2:-$SRC/out}"
OUT=$(cd "${2:-$SRC/out}" && pwd)
VERSION=$(sed -n '/^project(/,/)/s/^ *VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
VCPKG_LIB=$B/vcpkg_installed/arm64-osx-dynamic/lib

STAGE=$OUT/dmg
APP="$STAGE/Design Studio.app"
C=$APP/Contents
rm -rf "$STAGE"
mkdir -p "$C/MacOS" "$C/Frameworks" "$C/Resources/share/design-studio/licenses"
sed "s/@VERSION@/$VERSION/g" "$SRC/packaging/macos/Info.plist.in" > "$C/Info.plist"

cp "$B/bin/design-studio.app/Contents/MacOS/design-studio" "$C/MacOS/"
cp "$B/bin/design-studio-cli" "$B/bin/design-studio-mcp" "$C/MacOS/"

# Data: the program looks for ../share/design-studio beside its own folder.
S=$C/Resources/share/design-studio
cp "$SRC/LICENSE" "$SRC/THIRD_PARTY_LICENSES.md" "$SRC/README.md" "$S/"
cp -R "$SRC/examples" "$S/examples"
cp -R "$SRC/share/words" "$S/words"
cp -R "$SRC/app/sketch" "$S/sketch"
ln -s Resources/share "$C/share"
git -C "$SRC" rev-parse --short HEAD > "$S/commit.txt"

# Licences of what is inside.
L=$S/licenses
cp "$SRC"/packaging/windows/licenses/* "$L/"
mkdir -p "$L/steel-section-tables" && cp "$SRC"/library/steel/*GPL-*.txt "$L/steel-section-tables/"   # their data is in the program
rm -f "$L"/GCC* "$L"/mingw* "$L"/llvm* "$L"/webview2*
cp "$B/vcpkg_installed/arm64-osx-dynamic/share/opencascade/copyright" "$L/OpenCASCADE-LICENSE.txt"
D=$B/_deps
cp "$D/imgui-src/LICENSE.txt" "$L/DearImGui-LICENSE.txt"
cp "$B/vcpkg_installed/arm64-osx-dynamic/share/glfw3/copyright" "$L/GLFW-LICENSE.txt"
cp "$D/nlohmann_json-src/LICENSE.MIT" "$L/nlohmann-json-LICENSE.MIT"
cp "$D/opennurbs-src/LICENSE" "$L/openNURBS-LICENSE.txt"
cp "$D/stb-src/LICENSE" "$L/stb-LICENSE.txt"
cp "$D/quickjs-src/LICENSE" "$L/quickjs-ng-LICENSE.txt"
WL=$(find "$D" -name 'LICENSE.MIT' -path '*wgpu*' | head -1)
if [ -n "$WL" ]; then
  cp "$WL" "$L/wgpu-native-LICENSE.MIT"
else
  # The ready-built library comes without its licence: take it from the same version of its source.
  WV=$(sed -n 's/^set(AKRITI_WGPU_VERSION "\(v[0-9.]*\)".*/\1/p' "$SRC/cmake/WgpuNative.cmake")
  curl -fsSL "https://raw.githubusercontent.com/gfx-rs/wgpu-native/$WV/LICENSE.MIT" -o "$L/wgpu-native-LICENSE.MIT"
fi

# The libraries the programs need, gathered into Frameworks until nothing is missing.
find_lib() {
  local name=$1 d
  for d in "$B/bin" "$B/lib" "$VCPKG_LIB" "$D/wgpu_native_bin-src/lib"; do
    [ -e "$d/$name" ] && { echo "$d/$name"; return 0; }
  done
  return 1
}
deps() { otool -L "$1" | tail -n +2 | awk '{print $1}' | grep -vE '^(/usr/lib/|/System/)' || true; }

todo=("$C/MacOS/design-studio" "$C/MacOS/design-studio-cli" "$C/MacOS/design-studio-mcp")
i=0
while [ $i -lt ${#todo[@]} ]; do
  f=${todo[$i]}
  i=$((i + 1))
  for dep in $(deps "$f"); do
    name=$(basename "$dep")
    if [ ! -e "$C/Frameworks/$name" ]; then
      src=$(find_lib "$name") || { echo "cannot find $dep, needed by $f"; exit 1; }
      cp -L "$src" "$C/Frameworks/$name"
      chmod u+w "$C/Frameworks/$name"
      todo+=("$C/Frameworks/$name")
    fi
  done
done

# Point every reference inside the app, drop the build machine's search paths, sign again.
relink() {
  local f=$1 rpath=$2 dep p
  for dep in $(deps "$f"); do
    install_name_tool -change "$dep" "@rpath/$(basename "$dep")" "$f"
  done
  for p in $(otool -l "$f" | awk '/LC_RPATH/{r=1} r && $1=="path"{print $2; r=0}'); do
    install_name_tool -delete_rpath "$p" "$f"
  done
  install_name_tool -add_rpath "$rpath" "$f"
}
for f in "$C"/Frameworks/*.dylib; do
  install_name_tool -id "@rpath/$(basename "$f")" "$f"
  relink "$f" "@loader_path"
  codesign --force --sign - "$f"
done
for f in design-studio design-studio-cli design-studio-mcp; do
  relink "$C/MacOS/$f" "@executable_path/../Frameworks"
done
# The main program is signed with the app as a whole, below.
for f in design-studio-cli design-studio-mcp; do
  codesign --force --sign - "$C/MacOS/$f"
done

# DWG helper: one file that needs no .NET on the Mac. It is signed by the .NET SDK; leave it as it is.
dotnet publish "$SRC/tools/dwg" -c Release -r osx-arm64 --self-contained -p:PublishSingleFile=true \
  -p:PublishTrimmed=true -p:EnableCompressionInSingleFile=true -o "$B/dwg-publish"
cp "$B/dwg-publish/akriti-dwg" "$C/MacOS/design-studio-dwg"

codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"

cp "$SRC/packaging/macos/How to open.txt" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
DMG=$OUT/Design-Studio-$VERSION-Mac-AppleSilicon.dmg
rm -f "$DMG"
hdiutil create -volname "Design Studio $VERSION" -srcfolder "$STAGE" -format UDZO "$DMG"
(cd "$OUT" && shasum -a 256 "$(basename "$DMG")" > "$(basename "$DMG").sha256")
echo "done: $DMG"
