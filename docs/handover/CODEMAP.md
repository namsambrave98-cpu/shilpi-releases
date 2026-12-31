# Where things are

`docs/ARCHITECTURE.md` explains the core, renderer and layering. This is the map of what grew since.

```
core/    headless: document, commands, geometry, formats          (library akriti_core)
render/  WebGPU renderer, ray tracer (raytrace.cpp), sculpt layer
app/     desktop window: screens, panels, input
ai/      tools for AI apps and the AI tab, headless runner, updates
mcp/     design-studio-mcp (+ "Design Studio for Claude.mcpb")
cli/     design-studio-cli
link/    Grasshopper link (loopback connection)
python/  embedded Python module (not in the Windows builds)
tests/   doctest unit tests
tools/   dwg helper, Grasshopper plug-in, parity and audit tools, nest_bench, release scripts
packaging/windows/  NSIS setup, its tests, zip notes, licences
```

| Area | Core | App |
|---|---|---|
| Commands and typed input | `commands.cpp`, `*_commands.cpp`, `cursor.cpp` | `app.cpp`, `keymap.cpp`, `cursor_aids.cpp`, `command_options.cpp` |
| Surfaces and NURBS | `surfaces.cpp`, `nurbs_*.cpp` | `points_edit.cpp` |
| Solids, holes, meshes, SubD, cages | `modelling.cpp`, `solid_edit_commands.cpp`, `holes.cpp`, `mesh_*.cpp`, `subd*.cpp`, `cage.cpp` | `gumball.cpp`, `soft_edit.cpp` |
| 2D drafting (GstarCAD-like) | `core/src/draft/` (coroutine commands, `db.hpp`, LISP, DWG exchange `file.cpp`) | `app/src/draft/` |
| 2D and 3D as one file | `onefile.cpp` | `onefile_app.cpp` |
| Dimensions, hatches, text (`annotation_follow.cpp`: following and grips, `annotation_fields.cpp`: fields) | `annotation_*.cpp`, `draft/note.cpp`, `draft/commands_hatch.cpp` | `annotation_*.cpp`, `draft/dim_panel.cpp`, `draft/hatch_panel.cpp` |
| Layers, blocks, layouts, print | `layers.cpp`, `blocks.cpp`, `layouts.cpp`, `page_files.cpp` (SVG, pictures, print settings), `plotting.cpp`, `pdf_writer.cpp` | `layers_panel.cpp`, `layout_*.cpp`, `printer.cpp`, `print_window.cpp` |
| Materials, mapping, rendering | `materials.cpp`, `material_library.cpp`, `mapping.cpp`, `procedural.cpp`, `lighting.cpp` | `materials_panel.cpp`, `mapping_tools.cpp`, `render_tools.cpp` |
| `.3dm`, STEP, mesh files | `io*.cpp`, `on_convert_*.cpp`, `mesh_io.cpp` | |
| Sculpt | `core/src/sculpt/`, `sculpt_commands.cpp` | `sculpt_app.cpp`, `sculpt_ui.cpp`, `sculpt_visit.cpp` (in and out) |
| Mesh to STEP (Reverse) | `reverse_*.cpp` | `reverse_panel.cpp` |
| Nesting | `nesting.cpp` (General), `nesting_curves.cpp` (Ribbons, Surfaces), `draft/nest_job.cpp`, `draft/nest_split.cpp` (bent strips cut in two), `draft/commands_nest.cpp` | `draft/nesting_screen.cpp` |
| Structural steel | `parts/` (shared parts engine), `steel/` (model, joints in `steel/components/`, numbering, drawings, NC, reports), packs in `library/steel/` | `steel_ui.cpp`, `ribbon.cpp`; AI `ai/src/toolbox_steel.cpp`, terminal `cli/steel.cpp` |
| Sketch | | `app/sketch/` (web page), `sketch_screen*.cpp`, `sketch_workspace.cpp` |
| Rhino shortcuts import | | `rhino_keys.cpp`, `rhino_import.cpp` |
| Toolbars, menus, panels | | `shell.cpp`, `toolbars*.cpp`, `properties_panel.cpp`, `icons3d.cpp` |
| Updates, AI panel | `ai/src/update.cpp` | `update_ui.cpp`, `ai_screen.cpp` |

Core file names above are under `core/src/`, headers under `core/include/akriti/`, app files under `app/src/`.

Useful environment variables: `AKRITI_GRAPHICS=vulkan|dx12`, `AKRITI_TIMES=1` (frame timing),
`AKRITI_ECHO_LOG=1`, `AKRITI_UI_SCALE=2`, `AKRITI_STARTUP_COMMANDS`, `AKRITI_SCREENSHOT_FRAMES`.
The app writes `startup-log.txt` in its settings folder. A run that did not close properly
leaves its log there as `crash-log-<date>-<time>.txt`, which later starts do not push out (the last twenty stay).
