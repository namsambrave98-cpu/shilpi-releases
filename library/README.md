# Design Studio BIM Library

Ready-made types for Design Studio's BIM mode (the Lapin add-on), installed separately.

| Folder or file | What it holds |
| --- | --- |
| `sources.json` | The licence list: every source's author, address and licence, and where sizes come from. |
| `catalogue/*.json` | The items, one pack a file. Sizes are in metres. |
| `furniture.json` | The furniture and fixture model libraries: each one's address, SHA-256, licences, and what is left out. |
| `models.py` | Downloads those libraries and converts each model to GLB. No model is kept in git. |
| `build.py` | Refuses an item without an author, a source and an allowed licence; writes the credits; builds the packs with a running Lapin engine and reads each back. |

```sh
python3 library/build.py --check
python3 -m unittest discover -s library
python3 library/build.py --out dist --models   # about 100 MB of GLB models and their credits
```

The workflow **BIM library** builds the packs on GitHub and keeps them as the run's artifacts:
`Design-Studio-BIM-library.zip` with its `.sha256`, and `Design-Studio-BIM-Library-Setup.exe` for PCs without a
connection, which it also installs and removes once on Windows. Nothing is published.

## Installing

In Design Studio's BIM screen: **Library…** on the top bar. It downloads the zip,
checks its SHA-256, or takes a zip file you have, and unpacks it into Design Studio's settings folder. The
same window opens the folder and removes it. The setup file instead puts it in `bim-library` beside
Design Studio, and it is removed from Windows Settings.

**Download and install** takes `Design-Studio-BIM-library.zip` and `Design-Studio-BIM-library.zip.sha256` from the release of
this version of Design Studio (tag `vX.Y.Z`), so every release must carry both.

## Placing from the panel

With the library installed, **Library…** on the BIM screen's top bar opens a panel at the right. Search by name or open a
category, then double-click an item or press **Place**. Design Studio puts that one item into the project
(`link/src/bim_library.cpp`) and the BIM window starts the tool that places it (`lapin-addon/patches/0002-shilpi-place.patch`),
so the next click puts it down. A steel section has nothing to place: it is added to the project's profile libraries.
With an add-on built before that patch, the item is only added, and is picked from BIM's own tools.

## Using a pack by hand

In Lapin: **Manage → Project settings… → Type packs… → Import types…** for a `.lapintypes` file, and
**Manage → Profile libraries** for the steel `.lapinprofiles` file. A model from `models/` is brought in
with Lapin's furniture import, one GLB at a time, giving the licence listed for it in `models/index.json`.

## Before design use

The column, beam and footing sizes are common starting sizes, not a structural design. Steel sizes come
from a secondary listing of IS 808, and stair limits from a secondary summary of the National Building
Code of India. Check both against the documents and local rules.

Pipe sizes: the CPVC lists are nominal sizes (IS 15778), the drain list outside diameters (IS 13592). Lapin's
size suggestion reads a size as the pipe's bore, so check a suggestion against the maker's bore.
Sanitary fixtures, electrical devices, boards, valves, meters, reducers and trays have typical sizes that
have not been checked against a supplier's catalogue.

## Not in this library yet

Lapin has no kind of node for water pumps, water tanks, air-conditioner units or electric geysers, so none
is shipped with ports. The furniture models do include water heaters and air-conditioner units, as shapes
to place only. No pump or water tank is among them. The models carry no textures.
