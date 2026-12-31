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
| Grid | the origin; X and Y as spacings (`0 4*6000`), Z as levels (`0 4000`) |
| Column | one point per column; `Top` and `Bottom` are levels |
| Beam, Brace, Polybeam | the end points |
| Contour plate | its corners |
| Bolt, Weld | main part, the other parts, then the positions |
| Fit, Line cut, Polygon cut, Part cut, Chamfer, Split, Combine | the part, then the cut |

The tool stays on after each piece, until Esc. Settings (profile, material, class, position: on
plane, rotation, at depth) are options of the running command and, for picked pieces, fields in
the property pane. Profiles are typed as in the catalogue: `ISMB300`, `ISA75X75X8`, `IPE240`,
`HEA200`, `W12X26`, `CHS`/`SHS`/`RHS` sizes, or parametric ones like `PL10`, `FL100*8`, `D20`.

## Connections

| No. | Component | Pick |
|---|---|---|
| 144 | End plate | main part, secondary |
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
needs a look, red when it failed; the property pane says why. **Auto connection** (Ctrl+J) puts
144 or 146 on the open beam ends that meet a column or a beam, and 77 on beams that meet in line.
**Explode** turns a component into ordinary plates, bolts and welds.

## Marks, drawings, files

1. **Number** (Drawings & reports tab): equal parts get one mark (`b/1001`), equal assemblies too
   (`B/1`). A changed piece shows `(?)` until numbered again.
2. **Create drawings**: single part (W), assembly (A), connection (J) and general arrangement (G).
   **Drawing list** (Ctrl+L) shows them; double-click opens one. Export as PDF, DXF or SVG.
3. **NC files**: DSTV `.nc1`, one per part mark. **Plate DXF**: one outline per plate mark.
4. **Reports**: assembly, part, material (with 6 m and 12 m bars), bolt, weld, connection and
   drawing lists, as text or CSV.
5. **Export IFC**: columns, beams, plates, bolts and assemblies.

## Keys on this screen

Ctrl+C copy, Ctrl+M move, Ctrl+F components, Ctrl+L drawing list, Ctrl+J auto connection,
Ctrl+B report, Alt+Enter properties, Home zoom all, End previous view, Shift+Space zoom to
the selection, Enter repeats the last command, Esc interrupts. The rest of the program's keys
still work.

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

`find('steel')` lists every call. `see_view` shows a drawing with `view: 'drawing:B/1'`.
`examples/steel/portal.js` builds a five bay portal shed with its drawings.

```sh
design-studio-cli script examples/steel/portal.js -o portal.akr -o portal.ifc
design-studio-cli steel check portal.akr
design-studio-cli steel drawings portal.akr --out drawings --types W,A,J,G --to pdf
design-studio-cli steel nc portal.akr --out nc
design-studio-cli steel report portal.akr bolt
```

## Not there yet

Contextual toolbar, direct modification handles, component dialogs with pictures, saved settings,
selection switches, views made from grid lines, phases, editing on the drawing sheet, drawing
revisions beyond an issue mark, cloning, curved and twin members, bent plates, design checks,
and reading Tekla's files. Bolt data is one general set of head, nut and washer sizes; the
standard's name is carried as a label.
