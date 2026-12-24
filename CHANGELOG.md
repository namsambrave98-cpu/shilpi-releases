# Changes

## Unreleased
- Esc cancels a long command, import or file open and puts the model back as it was before it. The
  window keeps answering meanwhile and says what it is doing. Where the geometry kernel cannot be
  stopped, Shift+Esc starts Shilpi again with the model as it was.
- A fault keeps a copy of unsaved work before the program closes; unsaved work is also copied soon
  after each change, not only every 10 minutes.
- Previews that are slow to work out no longer run again while nothing changes.
- Fixed: the safety copies of other open models held the model on screen instead of their own.
- Options follows Rhino's layout, with new pages and settings: Advanced, Alerter, Display Modes,
  General, the Modeling Aids pages (Snaps, Nudge, SmartTrack and Guides, Cursor ToolTips, Gumball),
  Mouse, Selection Menu, View, colours, alias import and export, and folders for material pictures.
- Mesh doctor repair is several times faster on large meshes; MeshRepair a little faster.
- `InterpCrv` and `Curve`: live preview, AutoClose, PersistentClose, Close, Sharp, Undo, and Knots
  or Degree.
- `Offset`: Loose, Corner Smooth, Chamfer and None, Trim, Tolerance, OutputLayer; a flat curve is
  offset in its own plane.

## 0.3.0 (24 Dec 2026)
- One-direction scaling keeps flat faces flat; drawn shapes stay what they were.
- Command options picked by underlined letter; Offset, Curve Boolean and the drawing shapes gained
  Rhino's options.
- Import of Rhino shortcuts and aliases; multi-step macros.
- 2D uses the 3D dimensions and styles; Hatch previews and edits live.
- Sculpt: brush wall, materials, mesh view, offset, thickness, cuts.
- Reverse engineering window with Auto values, no patch limit, up to 18 control points, stray points ignored.
- Sketch: copy at 1x or 2x, sharper "Sketch on view".
- Nesting screen and `NEST`.
- Setup has the update address built in.

## 0.2.0 (24 Dec 2026)
- Renamed from Akriti to **Shilpi**.
- 2D drawing and 3D model in one file; Rhino-like Properties panel; left toolbar follows the tab.
- Typed units, Space as Enter; command fixes after trying every command.
- AI: MCP, AI tab, `shilpi-cli` without a window.
- Sketch screen; Sculpt tab; Reverse (mesh to STEP); Windows setup and update check.

## 0.1.0 (22 to 23 Dec 2026)
- Core: document, persistent names, commands, node graph with data trees, Python.
- Model 3D with four views, gumball, construction planes, snaps; surfaces, solids, meshes, SubD.
- Draft 2D in the manner of GstarCAD with DWG and DXF.
- BIM basics and IFC export (then put on hold).
- Rhino-like keys and interface; layers and layouts; materials, mapping and rendering; Grasshopper link.
- Speed and size work: redraw only what changed, smaller download, large models.

The full history is in Git (`git log --first-parent main`).
