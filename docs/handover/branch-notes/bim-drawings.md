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
- Seen with the real engine, in `link/src/lapin_session.cpp` (task A's file, not changed here): a connection
  is told of changes other connections made only with its next call, and `LapinEngine::nodes()`/`state()`
  count those in when that call is `doc.nodes` (stale or removed nodes). This task looks twice (`floorsNow`);
  `BimSync` still looks once.
- Checked: workflow "BIM add-on" run 52033565768 on 5350217 (Linux, real engine), all tests pass.
- Not tried: the window on screen, Undo of `LayersToBim` as a test of its own, and anything on Windows.
