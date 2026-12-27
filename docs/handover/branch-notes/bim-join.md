# feature/bim-join (BIM plan task H: the first round and the second joined)

`main` (68934b1) with feature/bim-groundwork, bim-print, bim-identity, bim-make, bim-drawings, bim-families
and bim-openings. Not feature/bim-rvt or bim-library. Not merged into `main`; nothing released.

## Changed while joining

- `registerLapinCommands` registers every BIM command, so the CLI and MCP server have `MakeBimElement`,
  `BimUpdate`, `BimBackground` and the rest.
- `MakeBimElement` and `BimUpdate` are in the File menu, on the Home ribbon (group BIM) and the classic Standard
  toolbar; the family and background commands are on the ribbon group too.
- On leaving BIM the floor plans are taken after every other step (`onBimLeaveLast`), so that they show cut
  walls and no background.
- Lapin's offered plans are drawn even when no solid changed, and are dropped afterwards.
- A shape edited in 3D shows no second, locked copy while hidden.

## Test copies

`.github/workflows/bim-join-test.yml`: zips only (no setup, so an installed release stays), the BIM add-on
inside, "[BIM test copy]" in the window title, no update check. Settings are shared with the installed app.

## Known limits

- Lapin's own Door and Window schedules do not list the families; "Doors and windows, with families" does.
- A click in BIM picks a window with its wall; double-click for the window alone.
- `bim.*` edits and Ctrl+S inside Lapin redraw plans as a plain cut until the BIM screen is left.
- 2D Ctrl+P still opens Plot. Materials are not carried into BIM.
- Never tried on a real PC.
