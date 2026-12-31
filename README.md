# Design Studio

Open-source CAD for drafting, 3D modelling and BIM over one document.

Design Studio (formerly Shilpi, and Akriti before that) is a desktop modeller for high-precision work at every
scale: jewellery (0.001 mm), furniture and fabrication (0.01 to 0.1 mm) and
architecture (1 mm to 100 m and more). It runs natively on Windows x64 (the
main target), Windows on ARM, macOS on Apple Silicon and Linux (x64 and ARM64),
and every part of it is free to install on as many computers as you like.

![Model persona](docs/images/model-persona.png)

**Carrying on the work?** Start with [docs/handover/HANDOVER.md](docs/handover/HANDOVER.md);
new contributors with [CONTRIBUTING.md](CONTRIBUTING.md), Claude sessions with [CLAUDE.md](CLAUDE.md).

## Releases

Setup files and update lists for Design Studio are on the [Releases page](../../releases). Installed copies
check it for updates. `occt_v8_0_0_mingw_arm64.patch` there is the change made to Open CASCADE
Technology 8.0.0 for the Surface (ARM64) build.

## What it does (version 0.7.0)

Added since this list was first written: Draft 2D and Model 3D in one file, Sculpt, Reverse
(mesh to STEP), Nesting, Sketch, Structural (steel detailing), materials and rendering, meshes and SubD, AI and command line
access, in-app updates. See [CHANGELOG.md](CHANGELOG.md).

## The base it started with

- **Draft 2D** works the way GstarCAD does: ribbon, command line with the usual
  short forms, layers, blocks, dimensions, sheets, PDF plots, and DWG and DXF
  files opened and saved.
- **Two personas over one 3D document.** *Model 3D* (four viewports, shaded) and *BIM* (perspective,
  IFC classes, levels, materials, quantity schedule). Switching persona never
  converts the file.
- **Typed commands** with autocomplete and history: about 60 commands such as
  `Box`, `Polyline`, `ExtrudeCrv`, `Revolve`, `Loft`, `Sweep1`, `Pipe`,
  `BooleanDifference`, `FilletEdge`, `Shell`, `Offset`, `Make2D`, `FlatProfile`,
  `SectionZ`, `Volume`, `Schedule`. Points can be typed (`10,20`, `@50,0`,
  `@100<45`) or clicked with object snaps (end, mid, centre, near, point, grid)
  and ortho. Right-click repeats the last command; middle-click opens a radial
  menu.
- **Exact NURBS B-rep geometry** from OpenCASCADE: booleans, fillets,
  chamfers, shells, offsets, sections and hidden-line 2D drawings.
- **Persistent face and edge names** that survive booleans and fillets, so
  parametric features keep pointing at the right faces.
- **Parametric node graph** with sliders, lists, about 30 node types and a
  Python node. Only nodes downstream of a change recompute.
- **Python scripting** inside the app, from the command line, and as an
  importable `akriti` module.
- **Files:** `.akr` (native, keeps everything), `.3dm` read and write
  (curves, NURBS surfaces, trimmed polysurfaces, layers, names, user text),
  SketchUp `.skp` read (surfaces, solids, blocks, layers, materials), STEP and IGES,
  STL, DXF (lines, arcs, circles, polylines, for laser and CNC cutting) and SVG.
- **AI**: Claude, ChatGPT's desktop app and other AI apps connect with one press and work in the open model, and
  the AI tab takes your own key or a model on your computer. See [docs/AI.md](docs/AI.md).
- **WebGPU viewport** (Direct3D 12, Metal or Vulkan, chosen per platform),
  with picking, window selection and models far from the origin kept sharp.

See [docs/ROADMAP.md](docs/ROADMAP.md) for what is still to come.

## Try it

```sh
design-studio                                   # the desktop app
design-studio-cli run examples/cabinet.txt -o cabinet.3dm
design-studio-cli script examples/house.js -o house.akr -o house.ifc -o house.png   # 3D, 2D and BIM in one script
design-studio-cli script examples/profiles.py -o profiles.dxf
design-studio-cli convert model.3dm model.step
design-studio-cli snapshot model.3dm view.png Perspective
```

```python
import akriti as ak
plate = ak.box((0, 0, 0), (600, 400, 18))
for i in range(4):
    ak.difference(plate, [ak.cylinder((120 + i * 120, 200, -1), 17.5, 20)])
ak.fillet(plate, 1)
print(ak.volume(plate))
```

## Build

You need CMake 3.24+, Ninja and a C++20 compiler. Dependencies:

| Platform | How dependencies arrive | Command |
|---|---|---|
| Windows x64 (MSVC) | vcpkg (`VCPKG_ROOT`), from a *Developer PowerShell* | `cmake --preset windows-x64` then `cmake --build --preset windows-x64` |
| Windows ARM64 | vcpkg, from an `amd64_arm64` or ARM64 developer prompt | `cmake --preset windows-arm64` |
| Linux x64 / ARM64 | system packages (see `.github/workflows/ci.yml`) | `cmake --preset linux-x64` |
| macOS Apple Silicon | vcpkg | `cmake --preset macos-arm64` |
| Windows x64 from Linux | MinGW-w64 cross compiler and a MinGW build of OpenCASCADE | `cmake --preset windows-x64-mingw-cross -DOpenCASCADE_DIR=...` |
| Windows on ARM64 from Linux | llvm-mingw and Rust; builds OpenCASCADE and wgpu-native too | `LLVM_MINGW_ROOT=... tools/build_windows_arm64.sh` |

wgpu-native, Dear ImGui, openNURBS, GLFW, nlohmann/json, stb and doctest are
downloaded at pinned versions during configuration. Run the tests with
`ctest --preset linux-x64` (or the preset for your platform).

## Layout

```
core/     headless geometry, document, commands, graph and file formats (no OS or GPU code)
render/   WebGPU renderer (wgpu-native), cameras, picking, snapshots
python/   embedded Python and the akriti module
app/      desktop shell: window, personas, panels, node canvas
cli/      design-studio-cli: scripts, conversion and pictures without a window (docs/CLI.md)
tests/    unit tests (doctest)
docs/     architecture, roadmap, user guide
```

## Licence

Design Studio is released under the Apache License 2.0 (see `LICENSE`). It uses
OpenCASCADE (LGPL 2.1 with an exception, always linked as a shared library),
openNURBS (MIT) and other open-source components listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). Using Design Studio on any number
of computers costs nothing. If you give a changed copy of OpenCASCADE itself to
people outside your organisation, share the source of those changes.

Design Studio's workflow follows ideas common to NURBS modellers (typed commands,
construction planes, object snaps). It is an independent project and is not
affiliated with any CAD vendor; it reads and writes `.3dm` through McNeel's
open-source openNURBS library.
