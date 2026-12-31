# BIM: Lapin inside Design Studio

The BIM screen is [Lapin](https://lapinbim.com) (MIT, C#/.NET engine and a web interface in its own
window), built from its source and run inside Design Studio's window. Design Studio carries none of its code.
Windows only. On a Surface the Intel/AMD build runs under Windows' emulation.

## Pieces

| What | Where |
|---|---|
| Lapin's window in the BIM screen | `app/src/lapin_screen.cpp` |
| The model between Lapin and the open file, saving | `app/src/lapin_workspace.cpp` |
| Calls to Lapin's engine (WebSocket on 127.0.0.1) | `link/src/lapin.cpp`, `lapin_session.cpp` |
| AI apps and `design-studio-cli` (`bim.*` in scripts) | `ai/src/bim.cpp` |
| `SendToLapin` (drawn walls, slabs, columns into BIM elements) | `link/src/lapin_commands.cpp` |
| Services: connect, sizes, boards (docs/BIM_MEP.md); families with sizes; Revit families | `lapin-addon/patches/0003-mep-families.patch` |
| Revit libraries: folders of families in BIM's lists, a template's types (docs/BIM_FAMILIES.md) | `ai/src/revit.cpp`, `app/src/bim_addon.cpp`, `lapin-addon/patches/0004-revit-libraries.patch` |
| Services drafting: layers per view, pipe and duct types with fittings, risers, isometric, check; the ribbon laid out as Revit's (docs/BIM_MEP.md) | `lapin-addon/patches/0005-mep-drafting.patch` |
| Revit files (`ImportRVT`) | `ai/src/revit.cpp`, `tools/rvt/` |
| 3D solids from the model | `core/src/bim_view.cpp` |
| Plan lines from the model (2D background) | `core/src/bim_plans.cpp` |
| Drawing layers into BIM elements, fetching Lapin's plans | `link/src/bim_drawings.cpp` |
| The Layers to BIM window on the drafting screen | `app/src/draft/bim_layers.cpp` |
| The library's items in the tools' own type lists (types go in on opening BIM; furniture when picked) | `link/src/bim_library.cpp`, `app/src/lapin_workspace.cpp`, `lapin-addon/patches/0002-shilpi-library.patch` |
| Getting the add-on | `app/src/bim_addon.cpp`, `packaging/windows/bim-addon.nsi` |
| Building it, pinned version, patches | `lapin-addon/`, `.github/workflows/bim-addon.yml` |

## How it works

- The `.ish` file holds the BIM model (a `.lapin` project) as `bim`. `.akr` is the older name of the same file.
- Lapin edits a copy in the temporary folder. Design Studio takes it back on leaving the BIM screen, on saving,
  on closing, and when Lapin saves (Ctrl+S there saves an open `.ish` with it).
- Undo in the BIM screen is Lapin's; undo in Design Studio never changes the BIM model, except to take back a
  `SendToLapin`: one Undo then reverses both sides, unless the model was changed in BIM since.
- `SendToLapin` sends closed solids as STEP to the floor at their level (added if missing) and asks Lapin to
  make walls, slabs, columns and beams real elements. Floors are never removed. The originals are hidden, not
  deleted, and remember their element (`bim.element`). Meshes, open surfaces and blocks stay in 3D. Materials
  and custom properties are not carried over yet.
- With the real engine a straight wall, a column and a rectangular slab arrive as real BIM elements
  (`tests/test_link.cpp`). Send the solid itself, not `asReferences`: Lapin finds no prism in a reference.
- What Lapin's New or Open shows when you leave the screen is what the file then holds.
- On leaving the BIM screen each floor's plan is Lapin's own (its DXF, door swings included; no texts,
  hatches or dimensions) on a locked layer `BIM plan::<floor>`; each line remembers its element. Only the
  lowest floor's layer starts on. A change that reaches the file another way (a save inside Lapin, `bim.*`
  from a script) shows a plain cut 1200 mm up until the screen is left again, or `BimPlans` is run.
- `LayersToBim "A-WALL:walls,A-FLOOR:floor,S-COLS:columns" "Level 1"` makes elements from the flat lines of
  those layers with Lapin's converter; `LayersToBimCount` says what it would make and changes nothing; the
  drafting screen has the same as a list (`LAYERSTOBIM`). The drawing's lines are kept and marked, so they
  are not made twice. Each line becomes its own wall: a wall drawn as two faces becomes two walls. A floor
  needs one closed outline. Columns take the type's size, not the outline's. Blocks (doors), texts and
  hatches are counted, not converted. The BIM screen has to have been opened once.

## Revit files

`ImportRVT` (Open Revit in the BIM screen, File > Import) runs `design-studio-rvt` (`tools/rvt/`), which reads the
file with BIMCraft's reader and writes IFC; Lapin imports that and `mep.convertToRuns` turns straight pipes,
ducts and cables into MEP runs. The file's levels replace the model's empty ones. A family (`.rfa`) is read by the engine itself instead (docs/BIM_FAMILIES.md).
Design Studio looks for the reader beside its own program, then in the add-on's folder; `SHILPI_RVT` names one.
The setups carry it, inside the part that can be unticked (`.github/workflows/release-build.yml` builds it).

Only part of a Revit file is read, and what is left out is listed after the import.

The risk, as BIMCraft states it (`docs/rvt-provenance.md` there): Revit's format has no public specification.
The reader was worked out from files and from rvt-rs, whose clean-room claim nobody checked, and some findings
are second-hand. Nobody has decided whether reading the format is lawful in any country or allowed by
Autodesk's terms. Shipping it is the owner's decision.

## Upgrades

Every Monday the workflow tries the newest Lapin when it has moved past `lapin-addon/PIN` and lists what is
new in the run's summary. To accept it, put that commit in `PIN` and publish the new add-on.

## In the setups

Both setups carry Lapin and the Revit reader, ticked, with a box to leave them out (`packaging/windows/design-studio.nsi`;
`/NOBIM` and `/BIM` do the same for a silent setup). `release-build.yml` takes the add-on zip from a "BIM add-on" run
named in `ADDON_RUN`: when `lapin-addon/` or its `PIN` changes, run that workflow and put the new run there.
Nothing is published as an add-on of its own.

## Not tested

Nothing here has run on a real Windows PC: the embedded window (typing, focus, screen scaling), starting
Lapin, finding its engine, and installing the add-on.
