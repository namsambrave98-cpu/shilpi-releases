# Furniture and fixture families from 3D

A family is a Shilpi block and a part of the same name in the BIM library.

| Command | What it does |
|---|---|
| `MakeFamily` | Solids (or one block) become a family: insertion point, name, type. Flat curves picked with them become its 2D symbol. |
| `EditFamily` | Opens the exact shape in 3D. Run it again and choose Save: every copy changes, in 3D and in BIM. |
| `PlaceFamily` | Copies placed with `Insert`, `Copy` or `Array` become BIM elements. The 3D copies are hidden, not deleted. |

All three are in the Blocks menu, and in AI apps and `shilpi-cli` like any command.

## How it works

- The `.ish` file keeps the exact shape as the block. The mark that makes a block a family is in its Url
  (`shilpi-family:<identity>:<IFC class>`), so renaming, editing and copying keep it.
- The BIM part holds triangles (fixed bodies). Its description says which family and version it came from,
  so it is rewritten only when the family changes. With BIM closed, families go in when the BIM screen opens.
  A BIM model with nothing placed in it is not saved in the file; its families are made again on opening.
- One Undo takes back both sides, unless the model was changed in BIM since.

## Limits

- Fixed sizes: a copy can be moved, turned about the vertical and mirrored, not scaled or tilted.
- Materials and colours are not carried into BIM yet.
- Open surfaces stay in the 3D family only. A family needs at least one closed solid.
- Moving or deleting a placed copy in 3D or in BIM does not move or delete the other side.
- Deleting a family block leaves its part in the BIM library.
- Doors and windows are task G.

## Tests

`tests/test_bim_families.cpp`; with a real engine through the "BIM add-on" workflow. Not tried on a PC.
