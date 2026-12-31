# Design decisions and their reasons

## Platform and libraries
- **C++20, not Rust.** OpenCASCADE, openNURBS and IfcOpenShell are C++; wrapping OCCT's handle classes
  for Rust is slow and error-prone.
- **OpenCASCADE 8** (7.6 also builds) for exact NURBS B-rep; **openNURBS** for `.3dm`.
- **WebGPU through wgpu-native**, not Diligent Engine: Diligent's Metal backend is commercial only.
  One shader language; Direct3D 12, Metal, Vulkan. No OpenGL.
- **Dear ImGui + GLFW** for now; the UI layer is kept thin so it can move to Qt 6 or a touch UI.
- **LGPL (OCCT) is linked dynamically** everywhere.
- **Apache 2.0** for Design Studio itself.
- **MinGW cross builds** (llvm-mingw for ARM64) because no Windows machine or CI was at hand. The MSVC
  presets and CI job exist but have never run.

## Core
- Objects are immutable and shared between undo states; a command is one transaction.
- Persistent face and edge names survive booleans and fillets; graph and history point at names.
- `ObjectMap` shares pieces between undo copies, for large models.
- Measurements are cached with objects; views redraw only when something changed (speed work).
- MinGW x64 builds use `-fno-ipa-ra`: GCC's register assumption across shared templates crashed nesting.

## 2D
- **DWG through a separate helper** (`tools/dwg`, ACadSharp + PdfPig, .NET, self-contained). LibreDWG
  is GPL; ODA costs money. A drawing that crashes the converter cannot take the app down. See `docs/DWG.md`.
- **One file for 2D and 3D** (`core/src/onefile.cpp`): the sides are synced on screen change, save and
  open, not on every edit. Model lines are the flat curves of 3D; text, hatches and blocks show locked in 3D.
- One set of dimension styles and one drawing routine for both screens.

## 3D and AI
- **Own sculpt engine** (no Blender code: GPL), with ZBrush's tool names and layout.
- **Mesh to STEP** in Geomagic Wrap's stages: repair, contours, patch layout, grids, surfaces; values on
  Auto from a tolerance. No patch limit; up to 18 control points; 0.5% stray points ignored by default.
- **Nesting** follows sparrow (MIT) for the optimiser; the screen follows Solid Edge 2D Nesting.
- **Grasshopper** runs inside the user's own Rhino through a small plug-in over 127.0.0.1. Rhino.Inside was
  ruled out (x64 emulation on ARM), Compute/Hops too (licence contention with an open Rhino).
- **AI**: three MCP tools (`get_model`, `run_script`, `see_view`) with JavaScript in QuickJS, no access to
  files or network, instead of fourteen tools: far fewer tokens. The app gave no
  access until asked; since 29 Dec 2026 the owner wants full access by default, with a switch to turn it off.

## Sketch
- A web page (`app/sketch/`) shown with WebView2 on Windows, so the same page could be tried in a browser
  first. Sketches are stored per person, not yet inside the `.akr`.

## Structural mode
- **One shared parts engine** (`core/src/parts`): a steel piece is numbers (section, points, cuts, holes); the screen
  mesh is made from them and OpenCASCADE is used only where an exact solid is needed, behind one thin layer.
- **Above 4000 parts holes are left off the screen** (drawings and files still have them): 100,000 parts with holes
  did not fit in memory otherwise.
- **Component numbers follow Tekla's** (144, 146, 141, 11, 40, 106, 1004...) so its users find them; the joints
  themselves are our own rules, not copied, and are not design-checked.
- **Own hidden line removal** for drawings, clipped to the piece or joint, instead of the general `make2D`.
- **First angle projection**, dimensions in whole millimetres, marks `b/1001` for parts and `B/1` for assemblies.
- **Sections** come from Osdag (IS), BOLTS (EN) and FreeCAD (US) data, LGPL, checked row by row; rejected rows are listed.

## Releases
- Per-user NSIS setup (no admin password); ARM64 setup refuses Intel PCs.
- In-app updates read `latest.json` (x64) or `latest-surface.json` (ARM64) from the public
  `shilpi-releases` GitHub releases; the download must match its SHA-256. Only binaries go there.
- Setups are unsigned. Options: OV certificate (about USD 150-300 a year) or SignPath (free for
  qualifying open-source projects).
