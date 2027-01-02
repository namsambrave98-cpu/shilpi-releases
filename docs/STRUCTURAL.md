# Structural mode

Steel detailing inside Design Studio, for people who know Tekla Structures: model members and
plates, connect them with numbered components, give equal pieces the same mark, and get shop
drawings, cutting files and lists. Pick **Structural** among the screen tabs, or type
`persona Structural`.

This is a first version. It does **no structural analysis or design checks**: connections are
sized by simple rules of thumb and must be checked by an engineer before anything is made.
It is not from, endorsed by or compatible in file format with Trimble or IDEA StatiCa.

## Model

| Tool | What to pick |
|---|---|
| Grid | the origin; X and Y as spacings (click the option and type `0 4*6000`), Z as levels (`0 4000`) |
| Column | one point per column, made as you click; `Top` and `Bottom` are levels |
| Beam, Brace, Polybeam | the end points |
| Contour plate | its corners |
| Bolt, Weld | main part, the other parts, then the positions |
| Fit, Line cut, Polygon cut, Part cut, Split, Combine (Edit tab), Chamfer | the part, then the cut |

The tool stays on after each piece, until Esc. Settings (profile, material, class, position: on
plane, rotation, at depth) show in the property pane while the command waits, and on the command
line. For picked pieces, change the fields in the pane and press **Modify**; **Reset** drops what
was typed. New pieces are `IS2062`. Profiles are typed as in the catalogue: `ISMB300`, `ISA75X75X8`, `IPE240`,
`HEA200`, `W12X26`, `CHS`/`SHS`/`RHS` sizes, or parametric ones like `PL10`, `FL100*8`, `D20`.

## Connections

| No. | Component | Pick |
|---|---|---|
| 144 | End plate | main part, secondary (one at a time) |
| 142 | Two sided end plate | main beam, two secondaries |
| 146 | Shear plate (fin plate) | main part, secondary |
| 141, 143 | Clip angle, two sided | main part, secondaries |
| 11 | Gusset | main part, braces |
| 77, 42 | Splice, column splice | the two parts |
| 14 | Joining plates (straight or at an angle) | the two parts |
| 106 | Haunch at apex | the two rafters |
| 40 | Haunch at a column | column, rafter |
| 1004 | Base plate | column, foot point |
| 1002, 1003 | Cap plate, stiffeners | part, point |

A component follows its members when they change. Its marker is green when fine, yellow when it
needs a look, red when it failed; the property pane says why. Its bolts start as M16 8.8 at every
depth (base plate anchors M24), whatever the beam: type another size on the Bolts tab, and have an
engineer size them. **Auto connection** (Ctrl+J) puts
144 or 146 on the open beam ends that meet a column or a beam, and 77 on beams that meet in line.
**Explode** turns a component into ordinary plates, bolts and welds.

## Marks, drawings, files

1. **Perform numbering** (Drawings & reports tab): equal parts get one mark (`b/1001`), equal
   assemblies too (`B/1`). A changed piece shows `(?)` until numbered again. **Numbering settings**
   opens the setup: what is compared (holes and part name to begin with) and the tolerance (1 mm).
2. **Create drawings**: single part (W), assembly (A), connection (J) and general arrangement (G).
   A single part drawing says which assemblies the piece goes into.
   **Drawing list** (Ctrl+L) shows them; double-click opens one. Export as PDF, DXF or SVG.
3. **NC files**: DSTV `.nc1`, one per part mark. **Plate DXF**: one outline per plate mark.
4. **Reports** (Ctrl+B): assembly, part, material (with 6 m and 12 m bars), bolt, weld, connection and
   drawing lists in a window, to read, copy to a spreadsheet or save as CSV. Files go beside the model
   unless you give a folder.
5. **Export IFC**: columns, beams, plates, bolts and assemblies. **STEP** and **IGES** get the exact solids
   with their holes.
6. **Clash** (select the pieces, then the other set): what overlaps or comes too near. Connected steel rests
   against itself everywhere, so with no clearance only a shared volume counts.

## Units

Steel is millimetres whatever the file's unit is. Points you pick or type (`x,y,z`) follow the file's unit; every
size, spacing, offset, level (Top, Bottom, grid levels) and length you read or type is mm.

## Mouse and keys

The keys are Tekla's. Press **Ctrl+Q** (Quick Launch) to find any command, component or drawing
by name, and see the full list under Options, Keys, *Structural*.

- Wheel zooms at the pointer, middle drag pans, Ctrl+middle drag turns, double middle click fits.
- Right click gives the menu, with **Interrupt** while a command runs. A middle click finishes a
  multiple pick, or repeats the last command.
- While picking a point, type a distance, or `x,y,z` (`@` from the last point, `$` on the view's
  plane, `!` in the model). Plain `x,y,z` are the model's in every view, unless you set a work plane of
  your own. X, Y and Z hold a coordinate.
- Snaps land on a member's own end points first, then on the shape.
- **Ctrl+C** copy, **Ctrl+M** move, **Shift+C / Shift+V** copy and paste properties, **Alt+arrows**
  and **Alt+Space** move and turn the profile, **Shift+I** inquire, **F** measure, **Ctrl+L**
  drawing list, **Ctrl+F** components, **Ctrl+J** AutoConnection, **Ctrl+B** reports.
- Plain letters are keys here. Click the command line first to type a command, or set
  *In Structural, letters are* to typing under Options, Keys.

## Selecting and changing

- The switch row under the views says what a click takes: kinds (parts, components, bolts, welds,
  grids, construction lines) and one of four levels (components, objects in them, assemblies,
  objects in assemblies). F2 takes all kinds, F3 parts only, Alt+click the assembly.
- A picked member or plate shows **handles**. Drag one (Shift: no snapping), or click a handle and
  move it alone with Ctrl+M. A member also shows its length: click it and type a new one. Handles of
  pieces a component made cannot be dragged.
- Dragging from a piece that is not picked draws a selection box. Ctrl+click takes a piece in or out.
- Double click a component for its **dialog**: a picture with the fields at the sizes, a tick beside
  each, OK, Apply, Modify, Get, and saved settings.
- A small **toolbar** by the pick (Ctrl+K) has class, position, copy and paste, show only this, and
  the piece's drawing.
- **Views** (right click): along a grid line or level, of the picked pieces, a work area round
  them, and the whole model again.

## From a script, an AI app or the terminal

```js
steel.grid({x: '0 6000', y: '0 5000', z: '0 4000'});
const c = steel.column([0, 0], {profile: 'ISMB300', top: 4000, bottom: 0});
const b = steel.beam([0, 0, 4000], [6000, 0, 4000], {profile: 'ISMB250', depth: 'Behind'});
steel.connect(144, c, b);
steel.number();
steel.draw('All');
steel.exportDrawings('drawings');
steel.exportNc('nc');
```

`find('steel')` lists the families of calls, and `find('steel connect')` the calls of one. What the
screen does, `steel.*` does: cuts and fittings, split and combine, assemblies, joint settings and
saved ones, handles, numbering, issue and delete of drawings, project names for title blocks.
`see_view` shows `drawing:B/1`, `joint:#57`, `assembly:B/1`, `elevation:A` or `plan:4000`.
`examples/steel/portal.js` builds a five bay portal shed with its drawings.

```sh
design-studio-cli script examples/steel/portal.js -o portal.akr -o portal.ifc
design-studio-cli steel check portal.akr
design-studio-cli steel drawings portal.akr --out drawings --types W,A,J,G --to pdf
design-studio-cli steel nc portal.akr --out nc
design-studio-cli steel report portal.akr bolt
```

## Not there yet

Phases, editing on the drawing sheet, drawing revisions beyond an issue mark, cloning, curved and
twin members, bent plates, custom components, nested sub-assemblies, named presets in the
property pane, Tekla's Concrete, Rebar and Analysis tabs, a drawn work-area box, joints in their own display style,
design checks, and reading Tekla's files. Bolt data is one general set of head, nut and washer
sizes; the standard's name is carried as a label.
