# The Draft persona: plan

Aim: someone who drafts in GstarCAD sits down and works without relearning.
AutoCAD's documented behaviour fills the gaps. Icons, wording of help and code
are Akriti's own.

## Screen

```
┌ Quick access: New Open Save SaveAs Plot Undo Redo │ persona switch ───────────┐
│ Ribbon tabs: Home  Insert  Annotate  Layout  View  Manage  Output             │
│ Home: Draw │ Modify │ Annotation │ Layers │ Block │ Properties │ Utilities     │
├ File tabs: Drawing1 *  Plan  +  ──────────────────────────────────────────────┤
│ Properties │                                                       │ palettes │
│ (Ctrl+1)   │   drawing area, dark, crosshair + pickbox, UCS icon   │ (docked, │
│            │                                                       │ closable)│
├ Model  Layout1  Layout2  + ───────────────────────────────────────────────────┤
│ Command line, 3 lines, resizable; F2 opens the full history                   │
└ coordinates │ SNAP GRID ORTHO POLAR OSNAP OTRACK DYN LWT QP │ scale │ clean ──┘
```

Classic workspace (menus and toolbars, no ribbon) comes after the ribbon works.
Both share one table of tools, so nothing is defined twice.

## How it behaves

- **Keys.** Space and Enter both finish or repeat. Typing anywhere goes to the
  command line, or to the cursor box when dynamic input is on. Esc cancels.
  F3 osnap, F7 grid, F8 ortho, F9 snap, F10 polar, F11 tracking, F12 dynamic
  input, Ctrl+0 clean screen, Ctrl+1 properties, Ctrl+9 command line.
- **Aliases belong to the persona.** In Draft, B is BLOCK, F is FILLET, E is
  ERASE, S is STRETCH, D is DIMSTYLE, LEN is LENGTHEN. In Model they keep their
  Rhino meaning. A drafter can edit the list.
- **Prompts.** The documented form: `Specify next point or [Close/Undo]:` with
  the default in angle brackets. Options are typed by their capital letters or
  clicked in the command line.
- **Mouse.** Wheel zooms at the cursor, wheel-drag pans, wheel double-click
  zooms to extents. Right-click opens a menu; quick right-click as Enter is a
  setting. Shift+right-click opens one-time object snaps.
- **Selecting.** Click adds, Shift+click removes. Left to right is a window
  (blue, solid), right to left is a crossing (green, dashed). At `Select
  objects:` W, C, F, WP, CP, L, P, ALL, R, A and U work. Select first or
  command first both work.
- **Grips.** Blue squares on selected objects; click one to stretch, Space
  cycles stretch, move, rotate, scale, mirror. Shift picks several.
- **Snaps.** End, Mid, Center, Geometric center, Node, Quadrant, Intersection,
  Extension, Insertion, Perpendicular, Tangent, Nearest, Apparent intersection,
  Parallel, each with its own marker, plus polar and object snap tracking.
- **Dynamic input.** Distance and angle boxes at the cursor, Tab to move
  between them, comma for coordinates.

## Data

- **Layers:** on, freeze, lock, plot, colour, line type, line weight,
  transparency, description; layer 0 and Defpoints as in DWG.
- **Objects:** colour (index or true), line type and scale, weight by layer, by
  block or own.
- **Line types** as dash patterns with LTSCALE, drawn on screen and in print.
- **Blocks:** definitions with a base point; inserts with scale, rotation and
  attributes; nested. Drawn once and repeated on the graphics card.
- **Styles:** text, dimension, multileader and table styles, by name.
- **Layouts:** paper with live viewports, each with its scale, frozen layers
  and lock. Plot by window, extents, limits or layout, with a pen table (.ctb
  style mapping kept in Akriti's own format).
- **Units:** the drawing's own units are kept, and opening never rescales. All
  four sample drawings are labelled inches, but one is plainly drawn in
  millimetres (dimensions of 2150 and 7550), so the label cannot be trusted; an
  import that would scale asks first. Another shows feet and inches, so
  architectural and engineering entry and display are in the first group.
- **Size:** the largest sample has 26,292 objects. Panning it must stay smooth
  on the ARM64 Surface, so 2D objects are batched by layer and line type
  instead of one draw call each.

## Code

Commands are step-by-step C++20 coroutines in `core/src/draft/commands_*.cpp`,
driven by one session (`akriti/draft/engine.hpp`) that the command line, mouse,
dynamic input and tests all feed. A drawing is a `MemDb` (`db.hpp`), read and
written as text by `file.cpp`; `tools/dwg` turns that text into DWG or DXF. The
screen is in `app/src/draft/`. `app.cpp` only hands over when the Draft persona
is active, so the 3D work goes on beside it.

## Order

Each group is finished, tried by hand and committed before the next.

1. Command engine, prompts, aliases, Space as Enter, selection sets, line
   types and weights on screen, layers.
2. Draw and Modify: LINE to HATCH, ERASE to PEDIT, clipboard.
3. Snaps, polar, tracking, dynamic input, grips.
4. Ribbon, properties, layer manager, status bar, file tabs.
5. DWG and DXF open and save, blocks and attributes.
6. Text and dimension styles, MTEXT, all dimension types, leaders, tables.
7. Layouts, viewports, plotting.
8. The weekly list, then Classic workspace.

Groups 1 to 7 and the weekly commands of 8 are done (December 2026). Still to
come: hatches that follow their boundary, table objects, the 35 later commands
in parity/GSTAR_COMMANDS.md and the Classic workspace.
