# Design Studio: notes for a Claude session

Design Studio (called Shilpi until 28 Dec 2026, and Akriti until 24 Dec) is a lightweight open-source CAD app: 2D drafting like
GstarCAD, 3D modelling like Rhino, BIM, sculpting, mesh-to-STEP, sheet nesting and a sketch screen
over one document. C++20, OpenCASCADE, openNURBS, WebGPU (wgpu-native), Dear ImGui.

**Read first:** `docs/handover/HANDOVER.md` (state, open tasks, known bugs, what was never tested),
then `docs/handover/CODEMAP.md` (where things are). `docs/handover/DECISIONS.md` says why.

## Build and test (Linux)

```sh
# packages: see .github/workflows/ci.yml, job linux-x64
cmake --preset linux-x64
cmake --build --preset linux-x64 -j
ctest --preset linux-x64            # render tests use the software Vulkan driver
```

Windows builds are cross-compiled from Linux: `docs/handover/BUILD_AND_RELEASE.md`.

## Product aims (keep to these)

- **Light and fast first.** Small download, snappy, opens on a low-end PC, graphics layer stays.
  Do not redraw or recompute what did not change.
- **3D follows Rhino** (commands, options, keys, panels); surface tools matter most.
  **2D follows GstarCAD** (simple, not AutoCAD's clutter). Improvements are welcome.
- **Windows x64 is the main target**, Windows ARM64 (Surface Pro 11) matters too. `core/`, `render/`
  and `python/` stay free of OS and CPU headers (`tools/check_core_portability.py`).
- Save: DWG from Draft 2D, Rhino 7 `.3dm` from Model 3D by default.
- Sketch: its own screen, Concepts-like, pen-first, polished.
- BIM is Lapin, run inside Design Studio as an add-on (docs/LAPIN.md). Do not rewrite it in C++.

## Rules

- Open-source dependencies only, free to install anywhere; record each in `THIRD_PARTY_LICENSES.md`.
  Nothing GPL linked into the program (so no Blender or LibreDWG code).
- Do not decompile or analyse Rhino or Grasshopper binaries. Use McNeel's public help, openNURBS and
  normal use. Copy no McNeel, GstarCAD or Autodesk code, icons, art or help text.
- This repository is public (`shilpi-releases`): source and releases live here together. Never commit
  keys, personal details, or anyone's drawings. Publishing a release, or installing anything on the
  owner's computers, needs the owner's yes each time.
- Say plainly what was not tested (Windows, the Surface, a pen, real files).

## Names that still say Akriti or Shilpi (on purpose)

Code namespace and identifiers (`ak::`, `akriti_*` targets, `AKRITI_*` CMake options and environment
variables, `SHILPI_*` environment variables), the old file type `.akr`, the settings folder
`%LOCALAPPDATA%\Akriti`, stored secret names, `tools/dwg/akriti-dwg.csproj` and `AkritiLink.gha`.
The repository is still `shilpi-releases` (renaming it is the owner's choice). Marks written into
people's files or shared between parts keep their spelling: `shilpiNest`, `SHILPI-OBJECTS`,
`shilpi-family:`, `bim.owner` = `shilpi`, `shilpi-models`, the add-on's `shilpi.place`, the Sketch
screen's `sketch.shilpi.test` (its saved data is filed under it) and the Mac bundle id.
The program and everything a user reads is Design Studio. Renaming the settings folder, the secrets or
the marks would lose people's settings or work. The installer and `mendApps` take over an installed
Shilpi and its AI app connections; keep that until nobody runs Shilpi.

## Working habits

- One branch per piece of work, merged into `main` with a merge commit; keep `ctest` green.
- A new command needs an icon (`app/src/icons3d.cpp`) if it appears on a toolbar, a line in the docs
  (`tools/commands_md.py`, `tools/parity_rhino.py`) and a test.
- New drag rectangles use `app/src/pick_box.hpp`.
- Version: `project(... VERSION x.y.z)` in `CMakeLists.txt` and `vcpkg.json`. Clear a cached
  `AKRITI_APP_VERSION` in old build folders after a bump.
