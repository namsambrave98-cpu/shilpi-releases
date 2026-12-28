#!/bin/sh
# Cross-build Akriti for Windows on ARM64 (Snapdragon X) from a Linux x64 machine.
# Needs: llvm-mingw (https://github.com/mstorsjo/llvm-mingw), Rust with the
# aarch64-pc-windows-gnullvm target, CMake, Ninja, Python 3, git, libclang.
# Usage: LLVM_MINGW_ROOT=/opt/llvm-mingw-... tools/build_windows_arm64.sh <work dir>
# Every dependency is open source; versions are pinned below.
set -eu
: "${LLVM_MINGW_ROOT:?set LLVM_MINGW_ROOT to the unpacked llvm-mingw folder}"
WORK=${1:-$PWD/build-woa}
SRC=$(cd "$(dirname "$0")/.." && pwd)
JOBS=${JOBS:-$(nproc)}
TC="$SRC/cmake/toolchains/llvm-mingw-aarch64.cmake"
mkdir -p "$WORK"
cd "$WORK"

# 1. OpenCASCADE 8.0.0 (LGPL 2.1 with exception), with a three-line patch so the
#    aligned allocator uses _aligned_malloc on every Windows compiler.
[ -d occt ] || git clone --depth 1 --branch V8_0_0 https://github.com/Open-Cascade-SAS/OCCT.git occt
git -C occt apply --check "$SRC/cmake/patches/occt_v8_0_0_mingw_arm64.patch" 2>/dev/null &&
  git -C occt apply "$SRC/cmake/patches/occt_v8_0_0_mingw_arm64.patch"
cmake -S occt -B occt-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TC" -DLLVM_MINGW_ROOT="$LLVM_MINGW_ROOT" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_LIBRARY_TYPE=Shared -DBUILD_MODULE_Draw=OFF -DBUILD_GTEST=OFF \
  -DBUILD_RELEASE_DISABLE_EXCEPTIONS=OFF -DBUILD_RESOURCES=OFF -DUSE_FREETYPE=OFF -DUSE_OPENGL=OFF -DUSE_GLES2=OFF -DUSE_D3D=OFF -DUSE_TBB=OFF \
  -DUSE_TCL=OFF -DUSE_FREEIMAGE=OFF -DUSE_RAPIDJSON=OFF -DUSE_DRACO=OFF -DUSE_VTK=OFF -DUSE_FFMPEG=OFF \
  -DUSE_OPENVR=OFF -DBUILD_USE_PCH=OFF -DINSTALL_DIR="$WORK/occt-install"
cmake --build occt-build -j "$JOBS"
cmake --install occt-build

# 2. wgpu-native v29.0.1.1 (MIT or Apache 2.0) for aarch64-pc-windows-gnullvm, so it
#    uses the same C runtime as the rest of the build (the MSVC release needs VCRUNTIME140).
[ -d wgpu-native ] || git clone --depth 1 --branch v29.0.1.1 --recurse-submodules \
  https://github.com/gfx-rs/wgpu-native.git wgpu-native
rustup target add aarch64-pc-windows-gnullvm --toolchain "$(sed -n 's/channel = "\(.*\)"/\1/p' wgpu-native/rust-toolchain.toml)"
mkdir -p wgpu-native/.cargo
cat > wgpu-native/.cargo/config.toml <<CFG
[target.aarch64-pc-windows-gnullvm]
linker = "$LLVM_MINGW_ROOT/bin/aarch64-w64-mingw32-clang"
ar = "$LLVM_MINGW_ROOT/bin/llvm-ar"
CFG
(cd wgpu-native &&
  BINDGEN_EXTRA_CLANG_ARGS_aarch64_pc_windows_gnullvm="--target=aarch64-w64-mingw32 -I$LLVM_MINGW_ROOT/aarch64-w64-mingw32/include" \
  CC_aarch64_pc_windows_gnullvm="$LLVM_MINGW_ROOT/bin/aarch64-w64-mingw32-clang" \
  cargo build --release --target aarch64-pc-windows-gnullvm)
W="$WORK/wgpu-native-woa"
mkdir -p "$W/include/webgpu" "$W/lib"
cp wgpu-native/ffi/webgpu-headers/webgpu.h wgpu-native/ffi/wgpu.h "$W/include/webgpu/"
cp wgpu-native/target/aarch64-pc-windows-gnullvm/release/wgpu_native.dll \
   wgpu-native/target/aarch64-pc-windows-gnullvm/release/libwgpu_native.dll.a "$W/lib/"

# 3. Akriti (Python scripting is not in this build yet).
cmake -S "$SRC" -B akriti-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TC" -DLLVM_MINGW_ROOT="$LLVM_MINGW_ROOT" \
  -DCMAKE_BUILD_TYPE=Release -DAKRITI_BUILD_PYTHON=OFF -DAKRITI_BUILD_TESTS=ON \
  -DOpenCASCADE_DIR="$WORK/occt-install/cmake" -DAKRITI_WGPU_DIR="$W"
cmake --build akriti-build -j "$JOBS"
cmake --install akriti-build --prefix "$WORK/Design Studio"

# 4. The DWG helper (ACadSharp, MIT), one file that needs no .NET on the PC. Needs the .NET 8 or newer SDK.
(cd "$SRC/tools/dwg" && dotnet publish -c Release -r win-arm64 --self-contained -p:PublishSingleFile=true \
  -p:PublishTrimmed=true -p:EnableCompressionInSingleFile=true -o "$WORK/dwg")
cp "$WORK/dwg/akriti-dwg.exe" "$WORK/Design Studio/bin/design-studio-dwg.exe"
echo "Windows ARM64 build in $WORK/Design Studio"
