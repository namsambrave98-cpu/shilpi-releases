# Changes

## Next
- 2D: text shows its own mixed fonts, heights, colours, stacked fractions and lists, and SHX fonts are read when they are
  beside the drawing or in a drafting program on the computer.
- DWG: new and edited objects saved the way other programs expect them (start points, dimension settings, views, angles);
  multileaders and tables of a drawing stay what they are when moved; real tables with `TABLEOBJECTS`.
- `PURGE` keeps layers, blocks and styles that only a sheet uses.
- `shilpi-cli draft` takes typed 2D command lines; scripts can check outlines, gaps and leftovers; `-o` no longer writes over
  the file it came from without `--in-place`.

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
