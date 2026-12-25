# Roadmap

Status as of version 0.1 (December 2026). Phases follow the build plan agreed
for the project, with fabrication output ahead of BIM authoring.

## Phase 0 — Foundation ✓

- [x] CMake presets for Windows x64, Windows ARM64, Linux x64/ARM64, macOS arm64, MinGW cross
- [x] Cross-builds from Linux for testers: Windows x64 (MinGW-w64) and Windows on ARM64 (llvm-mingw), see tools/build_windows_arm64.sh
- [x] vcpkg manifest; dynamic LGPL linking on every platform
- [x] CI workflow for all targets (needs the repository on GitHub to run)
- [x] OpenCASCADE 7.6 and 8.0 both supported (tested on Linux)
- [x] WebGPU through wgpu-native; viewport with grid and camera
- [x] Portability guard: no OS headers or CPU intrinsics in core/render/python

## Phase 1 — Core, viewport and commands ✓

- [x] Entity/component document, snapshot undo, transactions
- [x] Persistent face and edge names through booleans and fillets
- [x] Command engine: typed input, autocomplete, history, repeat, Enter/Esc
- [x] Four viewports (Top, Front, Right, Perspective), maximise, view menu
- [x] Object snaps (end, mid, centre, near, point, grid), ortho
- [x] ID-buffer picking, window selection
- [x] Radial command menu per persona
- [x] Embedded Python and the `akriti` module
- [x] Gumball: move along an axis, rotate about an axis, free move on the construction plane (scale handles still to come)
- [x] Construction planes per view: CPlane, CPlane3Pt, CPlaneOrigin, CPlaneElevation, CPlaneObject
- [ ] Wide lines and line styles on screen (hidden, centre)

## Phase 2 — Model persona and .3dm ✓ (first pass)

- [x] Extrude, revolve, loft, sweep (one rail), pipe, planar surfaces
- [x] Booleans, fillet, chamfer, shell, offset, cap, join, explode, split
- [x] Move, copy, rotate, scale, mirror, linear and polar arrays
- [x] .3dm read/write: curves, NURBS surfaces, trimmed polysurfaces, layers, names, colours, user text
- [x] STEP, IGES, STL
- [ ] Sweep 2 rails, network surface, blend surface
- [ ] Variable-radius fillets; edge picking in the viewport for fillets (names work from scripts)
- [ ] Blocks (instances) and groups
- [ ] .3dm pass-through for objects not converted (meshes, SubD, annotations) so saving never loses them
- [ ] Test the .3dm round trip on a folder of real project files

## Phase 3 — Fabrication and Draft persona (in progress)

- [x] Draft persona: white sheet, top view, drafting palette
- [x] Make2D (exact hidden-line) and plan/section cuts
- [x] Flat profiles laid on XY; DXF R12 (lines, arcs, circles, polylines) and SVG export
- [x] Trim, split, extend
- [ ] Curve booleans
- [x] Text, leaders and dimensions (linear, aligned, radius, diameter, angle); they follow moves and re-measure when scaled
- [x] Dimensions tied to corners, edges and centres, so they follow model edits
- [x] Hatches (lines, cross, grid, solid) with holes
- [x] Drawing sheets A4 to A0 with first- or third-angle views, a title block and vector PDF export
- [ ] Match the office title block layout exactly (fields are editable today; the layout is generic)
- [ ] Unroll developable surfaces; nesting of profiles
- [ ] Link objects to product IDs (user text works today)

## Phase 4 — Parametric nodes (first pass ✓)

- [x] Incremental DAG, list matching, cycle checks
- [x] Node canvas with sliders, points, links, add-node menu
- [x] Python node
- [x] Graph saved inside .akr
- [ ] Port a fabrication profile pipeline as a test case
- [ ] Nodes that reference picked document geometry by persistent name
- [ ] Clusters / user-defined nodes

## Phase 5 — BIM through IFC

- [x] BIM persona, IFC class, level, material on any object, quantity schedule
- [ ] IfcOpenShell import/export (IFC4 / IFC4.3)
- [ ] Levels manager, section box, discipline filters
- [ ] Walls, slabs, doors, windows as parametric elements
- [ ] MEP routing

## Phase 6 — Tablets and phones

- [ ] Touch/stylus shell over the same core and renderer (iOS Metal, Android Vulkan)

## Known limitations of 0.1

- Windows, Windows ARM64 and macOS builds are configured but have not been
  compiled on those systems yet; they compile in CI once the repository is on
  GitHub. Linux x64 is built and tested on every change.
- The viewport's shaded display uses one fixed material; renders for clients
  should go to Blender for now.
- Dear ImGui is the UI toolkit for now; a Qt 6 shell is the long-term plan for
  a polished product.
