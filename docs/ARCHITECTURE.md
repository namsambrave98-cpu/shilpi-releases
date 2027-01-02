# Architecture

Design Studio is three strictly separated layers plus thin front ends. The core never
includes an operating-system, window-system, GPU or CPU-specific header, so it
compiles unchanged for x64 and ARM64 on every platform
(`tools/check_core_portability.py` enforces this in CI).

```
            app/ (GLFW + Dear ImGui)        cli/ (design-studio-cli)        python/ (akriti module)
                     │                             │                          │
                     └──────────────┬──────────────┴───────────┬──────────────┘
                                    │                          │
                          render/ (WebGPU via wgpu-native)     │
                                    │                          │
                                    └──────────┬───────────────┘
                                               │
                core/ (C++20): document, commands, geometry, naming, graph, file formats
                                               │
                         OpenCASCADE 7.6–8.0  ·  openNURBS  ·  nlohmann/json
```

## Core (`core/`)

**Document** (`document.hpp`). Objects are entities with components:
geometry (a shape, see below, plus persistent face names) is always
present; `DraftingComponent` (linetype, lineweight, hatch), `BimComponent`
(IFC class, GUID, level, material, properties) and `ParametricComponent`
(the node that made it) are optional. Each persona reads the components it
needs; switching persona converts nothing.

Objects are immutable once stored (`shared_ptr<const Object>`). An undo step
is a snapshot of the object map. OpenCASCADE shapes share their underlying
B-rep data, so a snapshot copies pointers, not geometry. Every command, script
and graph update runs inside one `Transaction`, so it undoes as one step and
rolls back cleanly when it fails.

Solids of flat faces and straight edges (walls with openings, slabs, boxes,
plates, and such BIM elements) are kept as numbers: corners, edges and faces
(`flat.hpp`), about a twentieth of what the exact solid and its triangles take.
`Object::shape` is an `ak::Shape` (`shape.hpp`), which converts to a
`TopoDS_Shape` by itself. Then the exact solid is made, with every face, edge
and corner under the number it had, and the window lets go of it again once more
than 64 MB of them lie about unused. The screen, IFC, sizes, volume and area come
straight from the numbers. Anything with a curve in it, and an object that shows
isocurves, stays an OpenCASCADE shape. Code that goes through many objects
calls `fresh()`, which leaves nothing behind. `.ish` files hold the exact text
as before.

Long exports the person starts (`later.hpp`) go to another thread, `Beside` in
the app: they read a copy of the model (`later::copyOf`) whose exact shapes
share surfaces but no triangles with the window's, since triangles are the only
thing in a stored shape that changes. Files are written under another name and
renamed when whole.

Units: model space is millimetres in doubles; OpenCASCADE's default
tolerance (1e-7 mm) is kept. The document tolerance (0.001 mm by default)
is used for joins, sewing and exports.

**Persistent naming** (`naming.hpp`). OpenCASCADE renumbers faces after
every boolean or fillet. Each face gets a name when it is created
(`box#3.F2`); operations carry names forward with the history OpenCASCADE
reports (`Modified`, `Generated`, `IsDeleted`). Unchanged and modified faces
keep their names, split faces get `/1`, `/2` in a deterministic order, faces
generated from an edge are named after that edge (`fillet#9(E[box#3.F1|box#3.F4])`),
and edges are named by the faces that meet there. The graph, associative
dimensions (later) and scripts refer to faces and edges only by these names.

**Geometry** (`geometry.hpp`): primitives, curves, extrude, revolve, loft,
sweep, pipe, booleans (parallel, with coplanar-face clean-up), fillet,
chamfer, shell, offset, cap, join, explode, plane section, split, transforms,
measurements, flat profiles and exact or mesh-based hidden-line 2D views.

**Commands** (`commands.hpp`). A command declares its inputs (point,
number, text, choice, objects, repeating points) and a function. A
`CommandSession` collects inputs from any source — typed text, viewport
clicks, the selection, a script — and runs the command in one transaction.
The same registry feeds the command line, the tool palettes, the radial menu,
Python (`ak.run`) and `design-studio-cli`.

**Parametric graph** (`graph.hpp`). A DAG of typed nodes. Changing a
parameter marks that node and everything downstream dirty; `evaluate`
recomputes only dirty nodes in topological order. Inputs that carry lists are
matched item by item. Shapes from nodes marked *show* are baked into the
document as ordinary objects tagged with the node id and replaced in place on
each update. The Python node runs through a hook so the core does not depend
on Python.

**Files** (`io.hpp`). `.ish` is JSON with exact B-rep text per object and
every component, packed with gzip (`packed.cpp`: pieces of 1 MB on several
threads, and any unzip program opens it). `.akr` is the same as plain text, as
0.6.3 and older read it; both kinds are read by either name. `.3dm` goes through openNURBS: curves become exact B-splines
(lines, arcs, polylines stay exact); NURBS surfaces and trimmed polysurfaces
are rebuilt from their surfaces and trim curves, sewn, and closed into
solids. Export converts shapes with `BRepBuilderAPI_NurbsConvert` and writes
faces, loops, trims (with their p-curves), edges and vertices with tolerances.
STEP/IGES/STL use OpenCASCADE; DXF R12 and SVG are written directly.

## Renderer (`render/`)

wgpu-native gives one WebGPU API over Direct3D 12 (Windows x64 and ARM64),
Metal (macOS, iOS later) and Vulkan (Linux, Android later), with shaders in
WGSL. There is no OpenGL anywhere.

- **Precision.** All camera maths is in doubles. Each object's vertices are
  stored relative to its own box centre, and the per-object offset to the
  camera target is computed in doubles every frame; the GPU only sees small
  float values. Depth is reversed (near = 1) with an infinite far plane for
  perspective, which keeps 32-bit depth precise from 0.001 mm to kilometres.
- **Scene cache.** Tessellation (OpenCASCADE's mesher, deflection relative to
  the object's size) and GPU buffers are cached per object revision and shared
  by all viewports. The triangles stay in the shape, which also saves them, and in the graphics; an entry keeps
  only its lines and points (`SceneCache::lines`). `SceneCache::mesh` puts the whole together again when a snap,
  a window pick or a texture asks for it, and keeps the last 64 MB of those.
- **Shared shapes.** Objects with the same `TShape` at another place (members of blocks that are not scaled or
  mirrored, repeated parts of a STEP file) draw from one set of buffers once that saves enough (`SceneCache::Shared`): each has an
  offset and a turn of its own, and all are drawn in one instanced draw. Polygon meshes are not
  shared yet, nor what Copy and Array make: `xf::apply` copies the shape itself.
- **Drawing.** Shaded faces with a headlight and key light, edges and curves
  as lines (faces pushed back with depth bias), x-ray, a grid that adapts its
  spacing to the zoom and is clipped on the CPU, and command preview lines.
- **Picking.** An ID pass writes (object, face) or (object, edge) into an
  `RG32Uint` target on demand; clicks and window selection read it back.
- **Only what changed.** `ViewportRenderer::render` keeps what the last picture was made from (document
  change counter, camera, options, size) and does nothing when it is the same again. Lines that follow
  the cursor are laid over the finished picture by the app, not drawn into it, and the 2D canvas keeps
  the drawing as a picture under what moves. Whatever is asked for at every picture must be kept, not
  worked out again: sizes of objects come from `measure::` (document.hpp), never from `geom::` directly.
  `AKRITI_TIMES=1` prints where the time of a picture goes.
- **Slow graphics.** A moving view that takes over 42 ms a picture is drawn with fewer pixels
  (`DisplayOptions::sharpness`) until it stands still, as long as that helps.
- **Many objects.** Small shapes lie one after another in the shared buffers of `SceneCache::Pool`. When there
  are 150 or more, all that need nothing special (a thick or dashed line, a material, a mode of their own) are
  drawn in a few big draws; each vertex carries its object's seat, which leads to a row with colour and place.
  What is written for each object is measured from an anchor, so turning or moving the view writes none of it.
  The document's objects are an `ObjectMap`: a copy for undo shares its pieces, and two copies are compared by
  the pieces that differ. `Document::special()` lists the few objects that are more than a shape on a layer.
- **Large files.** `akriti_speed` (tests/speed_test.cpp) prints memory and time for a large drawing, many different
  and many equal parts, saving, opening and STEP. Run it before and after a change here; `ctest` runs a small one.
- **Off-screen.** The same renderer draws into textures for the app and into
  memory for snapshots and tests. On Linux it also runs on the software
  Vulkan driver (lavapipe), which is how CI tests rendering without a GPU.

## Front ends

- `app/`: GLFW window, WebGPU surface, Dear ImGui. Viewports are textures
  drawn in ImGui windows. The layer is deliberately thin so it can later move
  to Qt 6 or a touch UI without touching geometry.
- `cli/`: the whole of Design Studio without a window (docs/CLI.md), on the same core as the AI tools (`ai/`).
- `python/`: the `akriti` module, embedded (app, CLI, Python node) and as an
  extension module.

## Platforms

| Target | Graphics backend | Status |
|---|---|---|
| Windows x64 | Direct3D 12 | main target; MSVC preset and CI job; MinGW cross-build also available |
| Windows ARM64 | Direct3D 12 | MSVC cross-build preset and CI job (built, not run in CI) |
| macOS arm64 | Metal | preset and CI job |
| Linux x64 | Vulkan | built and tested every change (including rendering on lavapipe) |
| Linux ARM64 | Vulkan | preset and CI job on GitHub's ARM runners |

LGPL libraries are linked dynamically everywhere; macOS uses the
`arm64-osx-dynamic` vcpkg triplet in `cmake/triplets/` for that reason.
