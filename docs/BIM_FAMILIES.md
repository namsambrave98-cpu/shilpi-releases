# Families from 3D: furniture, fixtures, doors and windows

A family is a Design Studio block and a part of the same name in the BIM library.

| Command | What it does |
|---|---|
| `MakeFamily` | Solids (or one block) become a family: insertion point, name, type. Flat curves picked with them become its 2D symbol. |
| `EditFamily` | Opens the exact shape in 3D. Run it again and choose Save: every copy changes, in 3D and in BIM. |
| `PlaceFamily` | Copies placed with `Insert`, `Copy` or `Array` become BIM elements. The 3D copies are hidden, not deleted. |

All three are in the Blocks menu, and in AI apps and `design-studio-cli` like any command.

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

## Doors and windows

1. Model the frame and leaf, and one more closed solid for what goes out of the wall. Make it at least as deep as the wall.
2. `MakeFamily`, type Door or Window: pick everything, then the solid that cuts. It goes to the layer `Family opening`, which is off.
   A block becomes a door or window when such a solid is on that layer already.
3. `Insert` a copy where the wall is, at the sill height, and run `PlaceFamily`.

- The copy is grouped with the wall it stands in, and cuts it (Lapin's cutter bodies). Moving it along the wall or
  deleting it in BIM opens and closes the wall. Moved to another wall, it cuts that one once the BIM screen is left.
- In BIM a click picks the whole group, wall and all. **Double-click to pick the door or window alone** before moving
  or deleting it.
- They are listed in the BIM schedule "Doors and windows, with families", with family, floor, width and height, and go
  to IFC as `IfcDoor` or `IfcWindow` with their openings. Lapin's own Door schedule and Window schedule list only
  Lapin's door and window types, not these.
- Lapin gives them no swing in plan; draw one as flat curves in the family.

## Tests

`tests/test_bim_families.cpp` and `tests/test_bim_openings.cpp`; with a real engine through the "BIM add-on" workflow. Not tried on a PC.
