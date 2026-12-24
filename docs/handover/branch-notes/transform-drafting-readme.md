# transform-drafting

Branch `transform-drafting`, on top of main. Fetch: `git fetch transform-drafting.bundle transform-drafting`.

The transform part is already in main. What is new since main 06bd460 is the drafting part, with that main merged in.

## Shared files changed for drafting
- `core/include/akriti/document.hpp`, `document.cpp`: `Annotation` holds a style name, settings of its own, points, text runs
  and fills; annotation styles in the state; `Drafting` holds hatch fills and arrowheads; the summary counts texts and hatches.
- `core/include/akriti/drafting.hpp`, `drafting.cpp`: `build`, `resolve`, transforms of notes, `pieces`, `curveArrows`.
- `commands.hpp`: `InputSpec::window` (options in a window) and `acceptSegments` (one side of a polyline may be picked).
- `builtin_commands.cpp`: the old text, dimension, hatch and Make2D commands removed.
- `history.cpp`: `annotation::refresh` after every command, so areas and lengths follow their objects.
- `sections.hpp/.cpp`: `sections::clipped`, moved from `layout_print.cpp`. `layout_print.cpp`: hatch colours and solid hatches
  go under the lines, notes are drawn from their runs and fills.
- `io.cpp`, `io_3dm.cpp`, `io_3dm_plot.*` (`hatchName`, `hatchIndex`), `sheets.cpp`, `selection_commands.cpp`, `xform.cpp`,
  `transform_commands.cpp`, `command_helpers.hpp`, `draft/text.*`: small hooks for notes.
- `app.cpp`, `app.hpp`: `drawAnnotations`, `stylesWindow()`, `annotationProperties()`, double click on a text.
  `shell.cpp`: the Drafting tab, the Text, Dim and Hatch flyouts, the Dimension menu. `icons3d.cpp`: icons.
  `keymap.cpp`: `AnnotationStyles` and `notesCommand`. `layout_view.cpp`: details draw notes as the views do.
  `points_edit.cpp`: only PointsOn, EditPtOn, CurvatureGraph and ShowEdges take object names there, so that `Zoom All`
  no longer selects everything. `snaps.cpp`: points of notes. `viewport.cpp`: one line.
- New: `annotation.hpp`, `annotation_style.cpp`, `annotation_build.cpp`, `annotation_commands.cpp`, `hatching.*`,
  `hatch_commands.cpp`, `make2d_commands.cpp`, `note_json.*`, `io_3dm_notes.*`, `annotation_draw.cpp`, `annotation_panel.cpp`,
  `test_annotations.cpp`, `test_make2d.cpp`, `test_3dm_notes.cpp`.

## Toolbar groups
In place already: the Drafting tab, three flyouts and the Dimension menu, in `shell.cpp`.

## Tested
341 core, 1 render and 5 Python cases pass on Linux with OpenCASCADE 7.6. Not built on Windows with OpenCASCADE 8.
By mouse in the app: Dim, DimAligned, DimAngle, DimRadius, DimDiameter, DimOrdinate, Centermark, Text, Leader (to the preview),
Table, Dot, TextObject, Hatch, HatchBase, HatchBoundary, RevCloud, Arrowhead, Make2D, the styles window, Properties, a
dimension and a text on a page, PDF, opening a .3dm. The other commands were run by the automatic checks only.
The .3dm files were read back with openNURBS, not opened in Rhino itself.

## Still missing
Gradient hatches (read as solid), stacked fractions, draw order. Tables and areas come back from .3dm as text and lines.
On transforms: the SubCrv option, picked control points, CageEdit, Symmetry, Smooth.

## Changed for transforms (in main)
- `core/include/akriti/commands.hpp`, `core/src/commands.cpp`: commands may choose their prompts as they go
  (`CommandDef::next`), have options (`InputSpec::options`), a live `preview`, and read answers by name (`Answers`).
  Old commands with fixed `inputs` work as before. `CommandSession::view` tells a command about the view it is in.
- `core/src/builtin_commands.cpp`, `modelling_commands.cpp`, `everyday_commands.cpp`, `nurbs_commands.cpp`: the old
  transform commands removed; the new ones are in `transform_commands.cpp`, `array_commands.cpp`, `xform.*`.
- `core/include/akriti/geometry.hpp`, `core/src/geometry.cpp`: `closestPoint`.
- `app/src/app.cpp` (small): `commandArea` calls `optionRow()` and `promptText()`; `frame` calls `optionWindow()`;
  `viewport` calls `drawPreviewLabel()`; `previewLines` hands over to `commandPreview()`; `toolsFor` groups.
- `app/src/cursor_aids.cpp`: base point of a flow prompt, points held on a line or shape; the old transform preview removed.
- `app/src/app.hpp`, the CMake lists, tests, `docs/USER_GUIDE.md`, `docs/COMMANDS.md`, `docs/parity/RHINO_COMMANDS.md`.
- New: `app/src/command_options.cpp`, `tests/test_transforms.cpp`, `tests/test_flows.cpp` (random answers to every prompt).

## Not verified against Rhino itself
`Align` HorizCenter and VertCenter: Rhino's help does not say which way each lines up. Here HorizCenter
puts centres on one vertical line (same x) and VertCenter on one horizontal line (same y).
