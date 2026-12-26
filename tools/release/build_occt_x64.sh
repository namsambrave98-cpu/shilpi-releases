#!/bin/sh
# Cross-build OpenCASCADE 8.0.0 for Windows x64 with MinGW-w64, on Linux.
#   tools/release/build_occt_x64.sh <install dir>          e.g. $HOME/occt8-win
# Needs: cmake, ninja, git, g++-mingw-w64-x86-64-posix. Takes a while (the whole kernel).
# (The ARM64 kernel is built by tools/build_windows_arm64.sh.)
set -eu
OUT=$(realpath -m "${1:?give the install folder}")
SRC=$(cd "$(dirname "$0")/../.." && pwd)
WORK=${WORK:-$SRC/build/occt-x64}
JOBS=${JOBS:-$(nproc)}
mkdir -p "$WORK"
[ -d "$WORK/occt" ] || git clone --depth 1 --branch V8_0_0 https://github.com/Open-Cascade-SAS/OCCT.git "$WORK/occt"
cmake -S "$WORK/occt" -B "$WORK/build" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/mingw-w64-x86_64.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_LIBRARY_TYPE=Shared -DBUILD_MODULE_Draw=OFF -DBUILD_GTEST=OFF \
  -DBUILD_RELEASE_DISABLE_EXCEPTIONS=OFF -DBUILD_RESOURCES=OFF -DUSE_FREETYPE=OFF -DUSE_OPENGL=OFF -DUSE_GLES2=OFF -DUSE_D3D=OFF -DUSE_TBB=OFF \
  -DUSE_TCL=OFF -DUSE_FREEIMAGE=OFF -DUSE_RAPIDJSON=OFF -DUSE_DRACO=OFF -DUSE_VTK=OFF -DUSE_FFMPEG=OFF \
  -DUSE_OPENVR=OFF -DBUILD_USE_PCH=OFF -DINSTALL_DIR="$OUT"
cmake --build "$WORK/build" -j "$JOBS"
cmake --install "$WORK/build"
# The licence texts travel with every binary.
cp "$WORK/occt/LICENSE_LGPL_21.txt" "$WORK/occt/OCCT_LGPL_EXCEPTION.txt" "$OUT/"
echo "OpenCASCADE in $OUT (give cmake -DOpenCASCADE_DIR=$OUT/cmake)"
