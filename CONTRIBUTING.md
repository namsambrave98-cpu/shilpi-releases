# Start here, new contributors

Welcome. In this order: `README.md` (what Design Studio is), `docs/handover/HANDOVER.md` (state, open work,
known bugs), `docs/ARCHITECTURE.md` and `docs/handover/CODEMAP.md` (how it is put together),
`docs/handover/DECISIONS.md` (why). `CLAUDE.md` holds the product aims and rules everyone keeps to,
with or without Claude.

## Working together

- Build and test on Linux first (`docs/handover/BUILD_AND_RELEASE.md`); it is the only platform where
  the whole test suite has been run natively.
- One branch per piece of work, a pull request into `main`, `ctest` green before merging.
- Files many areas touch, so agree before big changes: `app/src/app.cpp`, `app.hpp`, `shell.cpp`,
  `keymap.cpp`, the `CMakeLists.txt` files.
- CI is started by hand (Actions > CI > Run workflow). Its Windows, macOS and ARM jobs have never run.

## A Mac version (Apple Silicon)

**Already there:** the `macos-arm64` CMake preset (vcpkg, dynamic OpenCASCADE), a CI job, Metal through
wgpu-native, a Cocoa window surface and Mac branches for fonts, settings folder, file dialogs and the
local AI connection. `core/`, `render/` and `python/` hold no Windows headers.

**Never compiled or run on a Mac.** Expect build errors first. Then, known gaps:

| What | Today | Where |
|---|---|---|
| Sketch screen | WebView2 (Windows); elsewhere opens in the browser. Needs a `WKWebView` host | `app/src/sketch_screen_win.cpp`, `sketch_screen.cpp`, `app/sketch/js/host.js` |
| DWG/DXF | The helper is looked for through `/proc/self/exe`, which a Mac lacks: fix, then publish `tools/dwg` with `-r osx-arm64` | `core/src/draft/files.cpp` (`converter()`) |
| Printing | Windows only; PDF works | `app/src/printer.cpp` |
| Saved API keys | Windows Credential Manager; elsewhere forgotten on exit. Needs the Keychain | `ai/src/secrets.cpp` |
| Pen and touch | Windows messages | `app/src/pen_touch.cpp` |
| Keys | Shortcuts say Ctrl; decide what Cmd does | `app/src/keymap.cpp` |
| App bundle | Files are found in `../share/design-studio` beside the program; lay out the `.app` to suit, or change `programFolder()` users | `cmake/AkritiInstall.cmake`, `app/CMakeLists.txt` |
| Updates and setup | The update only launches a Windows setup; a Mac needs a `.dmg`, signing, notarisation and its own update list | `ai/src/update.cpp`, `app/src/update_ui.cpp`, `packaging/` |
| Grasshopper, Rhino shortcut import | Look for Rhino in Windows places | `app/src/gh_setup.cpp`, `rhino_import.cpp` |

## Nesting

- Engine `core/src/nesting.cpp` (`core/include/akriti/nesting.hpp`), 2D job and command
  `core/src/draft/nest_job.cpp`, `commands_nest.cpp`, screen `app/src/draft/nesting_screen.cpp`.
- Tests `tests/test_nesting.cpp`, `test_nest_job.cpp`; benchmark `tools/nest_bench`; guide
  `docs/NESTING.md`; screen reference `docs/research/solid-edge-nesting-ui.md`.
- State: works and is in 0.3.0; a real 792-part job takes 16 sheets in 8 minutes (NestFab: 15).
- Open: denser packing (branch `experiment/nesting-search`), DXF/DWG import and export from the screen
  (untried), odd-shaped sheets, remnants, common-line cutting, lead-ins, sheet priority, repeat
  strategy, filler parts, Solid Edge import.

## Mesh to STEP

- Core `core/src/reverse_*.cpp` (`core/include/akriti/reverse.hpp`), window `app/src/reverse_panel.cpp`.
- Commands: `ReverseEngineer` (the window), `MeshDoctor`, `DetectContours`, `ReverseEstimate`,
  `ConstructPatches`, `ConstructGrids`, `FitSurfaces`, `AutoSurface`, `ExactSurface`, `SurfaceDeviation`.
- State: in 0.3.0; tested on Linux only with test meshes.
- Open: compare with Geomagic Wrap on real sculptures; about 4% of patches on a detailed head fold in
  hair and creases; editing the patch layout (Wrap's Shuffle, Relax and Repair); speed and memory on
  very large scans. Wrap's defaults are listed in `docs/handover/HANDOVER.md`.
