# Branches

`main` holds everything. Every feature branch below is fully merged into it; they are kept so each
piece of work can be read on its own (`git log main..merged/<name>` is empty, as expected). Notes
written when each was handed over are in `branch-notes/`.

| Branch | What it did |
|---|---|
| `merged/draft-gstar` | GstarCAD-style 2D drafting |
| `merged/nurbs-breps` | NURBS curves, surfaces and their tools |
| `merged/layers-layouts` | Layers, layouts, clipping planes, printing |
| `merged/materials-mapping` | Materials, texture mapping, rendered view |
| `merged/transform-drafting` | Scale, array, align, annotation, hatches, Make2D |
| `merged/grasshopper-link` | Grasshopper definitions from the user's own Rhino |
| `merged/toolbars` | Left toolbar follows the tool tab |
| `merged/selection-boxes` | Window (solid) and crossing (dashed) boxes |
| `merged/one-app` | 2D and 3D in one file |
| `merged/properties-panel` | Properties pages like Rhino |
| `merged/mesh` | Mesh commands, speed and size work |
| `merged/command-testing` | Every command tried; options and fixes |
| `merged/mcp-ai` | MCP, AI tab, headless command line |
| `merged/release` | Windows setup, its tests, in-app updates |
| `merged/sketch`, `merged/sketch-capture` | Sketch screen, copy and view grabs |
| `merged/sculpt`, `merged/sculpt2` | Sculpt tab |
| `merged/mesh-to-step`, `-2`, `-3` | Reverse engineering to STEP |
| `merged/dimensions` | One dimension and hatch system for 2D and 3D |
| `merged/rhino-keys` | Import of Rhino shortcuts and aliases |
| `merged/nesting` | True-shape nesting and its screen |
| `experiment/nesting-search` | **Not merged, not finished:** tries at a denser packing search |

Source of the Windows builds: 0.2.0 is commit `95b89d6`, 0.3.0 is commit `1cda258`. The tag `v0.3.0` belongs to
the release of the setup files, not to the source.

The history was republished with some names and notes taken out, so commit ids quoted in the notes
under `branch-notes/` no longer match; find those commits by their messages.

## Releases

- v0.5.1 (26 Dec 2026): built from commit `7807698` on `build/bim-setup`, which is `main` with `release/0.5.0` and
  `feature/bim-mcp` merged in. Both are in `main` now. The one print list and safe sending are not in it.
- v0.6.0 (draft, 27 Dec 2026): Windows setups built from commit `7448b2c` and the Mac disk image from `c5e4c98`, both
  on `release/0.6.0`, which is in `main`. Not published when this was written.
- v0.6.2 (28 Dec 2026): built from commit `7270fc8` on `release/0.6.2`, which is in `main`.
- v0.6.3 (31 Dec 2026): Windows setups and the Mac disk image built from commit `3681110` on `release/0.6.3`, which is in
  `main`. The tag `v0.6.3` stands one fix earlier, at `71aadde` (Length's Part on a solid); only GitHub's source files go by it.
- v0.7.0 (draft, 31 Dec 2026): Windows setups built from commit `2d38004` on `release/0.7.0`, the Mac disk image from
  `530e5d7`, which differs in notes and the Mac workflow only. Both are in `main`. Not published when this was written.
