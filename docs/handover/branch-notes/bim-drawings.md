# feature/bim-drawings (BIM plan task E: 2D and BIM both ways)

Based on feature/bim-groundwork (5c4ee83). feature/bim-join did not exist yet.
Notes for the session that joins it (task H), not instructions.

- Shared files changed: `link/src/lapin_commands.cpp` (one include, one call to `registerBimDrawingCommands`),
  `app/src/app.cpp` (`setBimLayersHost`), `app/src/draft/panels.cpp` (include and one call),
  `app/src/draft/ui.cpp` (one ribbon panel). Task files C, D and F may add lines at the same places.
- New headers: `core/include/akriti/bim_plans.hpp`, `link/include/akriti/link/bim_drawings.hpp`,
  `app/src/draft/bim_layers.hpp`. `core/src/onefile.cpp` needed no change.
- `bim.*` script edits and Ctrl+S inside Lapin redraw plans as the plain cut (`ai/src/bim.cpp` could call
  `link::refreshBimPlans` after `bim::showModel` to close that).
- Not tried: the window on screen, and anything on Windows.
