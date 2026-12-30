# Building and releasing

## Linux (development and tests)

Ubuntu 24.04, packages as in `.github/workflows/ci.yml` (job `linux-x64`), then:

```sh
cmake --preset linux-x64 && cmake --build --preset linux-x64 -j && ctest --preset linux-x64
```

## Windows, cross-built from Linux (how every release so far was made)

Also install: `g++-mingw-w64-x86-64-posix nsis zip`, and the .NET 8 SDK.

**Intel and AMD (x64)**
```sh
tools/release/build_occt_x64.sh $HOME/occt8-win          # once
OCCT_DIR=$HOME/occt8-win tools/release/release.sh x64
```

**Surface and other ARM64 PCs.** Get llvm-mingw (release 20251202, ucrt, ubuntu x86_64) and Rust.
`tools/build_windows_arm64.sh <work>` builds OpenCASCADE (with `cmake/patches/occt_v8_0_0_mingw_arm64.patch`)
and wgpu-native v29.0.1.1 once, into `<work>/occt-install` and `<work>/wgpu-native-woa`. Then:
```sh
LLVM_MINGW_ROOT=/opt/llvm-mingw-... OCCT_DIR=<work>/occt-install WGPU_DIR=<work>/wgpu-native-woa \
  tools/release/release.sh arm64
```

`out/` then holds the test zip, the setup, the update list (`latest.json` or `latest-surface.json`) and
checksums. `NOTES="what changed"` fills the list's note.

`tools/release/release.sh` and `build_occt_x64.sh` put the steps of the scripts used for 0.3.0 into one
place for this repository.

**What was verified from a fresh clone (24 Dec 2026):** the Linux build and tests; publishing the DWG
helper for x64; building the Grasshopper plug-in; `make_setup.sh` on the released 0.3.0 x64 zip.
**Not run as written:** `build_occt_x64.sh` (stopped part way; it takes hours on a 4-core machine),
`release.sh` for either kind, and the ARM64 build script. Expect to fix small things on first use.

## Mac (Apple Silicon)

Built by GitHub Actions: `.github/workflows/mac.yml` (runs on pushes to `mac-release`, or by hand from
Actions > Mac app). The disk image is kept as a file of the run. On a Mac with vcpkg and the .NET 8 SDK:

```sh
cmake --preset macos-arm64 && cmake --build --preset macos-arm64 && packaging/macos/make_dmg.sh
```

The app has no Python (as on Windows), does not check for updates, is signed ad hoc and is not
notarised, so the first start needs "Open Anyway" in System Settings. Signing properly needs an Apple
Developer account. Intel Macs are not built.

## Testing a Windows build

- `packaging/windows/test_setup.sh out/Design-Studio-windows-x64.zip` runs install, upgrade and uninstall
  checks in Wine (35 passed for 0.2.0).
- Test programs land in `build/release/tests-<kind>/`; the x64 ones run under Wine.
- Wine cannot compile the Direct3D shaders: set `AKRITI_GRAPHICS=vulkan`. Run Wine with a clean
  environment (`env -i`). Direct3D, pen, scaling and printing need a real PC.

## Publishing a release (needs the owner's yes)

**The app icon** is not in the public source. Attach `design-studio.ico` to a release that stays a **draft**, with
the tag or title `build-files`; **Release build** takes it from there. **Actions > Release > Run workflow**
(`.github/workflows/release.yml`) does steps 2 and 3 below in one go, for the branch and run numbers named in it.

1. Raise the version in `CMakeLists.txt` and `vcpkg.json`; update `CHANGELOG.md`, the zip notes in
   `packaging/windows/zip/` and `docs/release-notes-X.Y.Z.md`.
2. Push a branch `release/X.Y.Z`: **Release build** makes the two setups (BIM and the Revit reader inside, with a
   box to leave them out), tries the box in Wine, and tries both setups on real Windows (`try-setup.yml`). Run **Mac app** on the same branch for the disk image.
3. Put the run numbers in `.github/workflows/release-draft.yml` and push it to `release/draft`. That makes a
   **draft** with everything, which only people with write access see.
4. Try the draft's setups on real PCs. Note the source commit in `docs/handover/BRANCHES.md`.
5. The owner opens the draft under Releases, keeps "Set as the latest release" ticked and "pre-release" off, and
   presses **Publish release**. It must carry both setups, both update lists, the OpenCASCADE patch (LGPL) and the
   BIM library zip with its `.sha256` (Design Studio fetches it from its own version's release).
   **Installed copies trust these files:** anyone with write access here can publish an update.
6. Installed copies read `releases/latest/download/latest.json` (or `latest-surface.json`) and offer the update
   under Help > Check for updates. Copies older than 0.3.0 need the setup once. Copies up to 0.5.1 cannot fetch a
   setup past 128 MB: their lists leave the size out (`OMIT_SIZE=1`) so that the note saying so is shown.

Setup names: `Design-Studio-Setup-X.Y.Z-Intel-AMD.exe`, `Design-Studio-Setup-X.Y.Z-Surface.exe`.
