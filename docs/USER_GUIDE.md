# Using Akriti

## The screen

- **Persona tabs** (top left): *Draft 2D*, *Model 3D*, *BIM*. They change the
  view layout, the tool palette and the display; the document stays the same.
- **Tool palette** (left): the persona's commands. Hover for help.
- **Viewports** (centre): Top, Front, Right and Perspective. Click a view's
  name for its menu (change view, zoom extents, maximise, shaded, x-ray).
- **Side panel** (right): *Properties* of the selection (name, layer, colour,
  size, volume, user text, BIM data, face names), *Layers*, *Schedule* (BIM)
  and *Python*.
- **Command line** (bottom): type commands and values here.
- **Status bar**: cursor coordinates, snap toggles, units, current layer.

## Mouse

| Action | Effect |
|---|---|
| Left click | Pick a point for the running command, or select an object |
| Shift / Ctrl + click | Add to / remove from the selection |
| Left drag | Window selection (drag right) or crossing (drag left) |
| Right drag | Orbit (perspective) or pan (parallel views); Shift pans |
| Middle drag | Pan |
| Wheel | Zoom at the cursor |
| Right click | Enter: finish input, or repeat the last command |
| Middle click | Radial menu with the persona's eight main commands |
| Alt (held) | Turn snaps off while moving |

## Keyboard

| Key | Effect |
|---|---|
| Enter or Space | Finish input / repeat last command |
| Esc | Cancel the command, or clear the selection |
| Up / Down | Command history |
| Tab | Complete the command name |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+S, Ctrl+O, Ctrl+N | Save, open or import, new |
| Ctrl+E | Zoom extents in every view |
| Delete | Delete the selection |
| F4 / F7 / F8 | Shaded on/off, grid on/off, ortho on/off |

## Typing points and values

- `10,20` or `10,20,5` — a point on the view's construction plane
- `@50,0` — 50 mm along x from the last point
- `@100<45` — 100 mm at 45° from the last point
- a number — a distance, radius, height or count when the prompt asks for one
- `#3` — object number 3; `all`, `last`, `sel` — object sets
- `enter` — finish a list (in scripts: `BooleanDifference #1 enter #2`)

## Files

*File > Open or import* reads `.akr`, `.3dm`, `.step`/`.stp` and
`.iges`/`.igs` (you can also drop files on the window). *Save* writes `.akr`,
which keeps everything, including the node graph. *Export* writes `.3dm`,
STEP, IGES, STL, DXF and SVG — all objects or only the selection.

## Nodes

Press **Nodes** in the top bar. Right-click the canvas to add nodes, drag from
an output dot to an input dot to connect, drag a node's title to move it,
Delete removes the selected node. Shapes from nodes set to *show* appear in
the model and update when a slider changes. The Python node gets inputs `x`,
`y`, `z`; the variables named in its *outputs* field (default `a`) become its
outputs.

## Python

The *Python* tab runs scripts against the open document as one undo step.
See `examples/profiles.py` and the functions in `python/src/bindings.cpp`
(`ak.box`, `ak.cylinder`, `ak.difference`, `ak.fillet`, `ak.flat_profile`,
`ak.volume`, `ak.run("any command line")` …).
