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

## Sizes, formulas and materials

- Every family has a width, a depth and a height in BIM (`W`, `D`, `H`). Bars, legs, handles and mouldings keep their size;
  the wide stretches between them give. A shape with no such stretch, a round top for one, grows evenly.
- Change them on the placed one in Properties or by its handles in plan and 3D, or for all in Studio > Parts, where named
  sizes, more parameters and formulas (`H = W * 1.5`) can be added. What you add there is kept when the 3D shape changes.
- A size too small for the fixed pieces is refused, and says so.
- A copy scaled in 3D arrives with its own width, depth and height.
- Materials come with the family, by name, colour and transparency.

## Limits

- Not tilted: a copy can be moved, turned about the vertical, mirrored and scaled along its own sides.
- The sizes are the overall width, depth and height. Parameters that move one part of a shape (a shelf, a rail) need Lapin's Parts editor.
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
- A door or window family placed from Studio > Part turns itself along the wall clicked, sits in the middle of its thickness and cuts
  it; a window stands at 0.9 m, to change in Properties.
- In BIM a click picks the whole group, wall and all. **Double-click to pick the door or window alone** before moving
  or deleting it.
- They are listed in the BIM schedule "Doors and windows, with families", with family, floor, width and height, and go
  to IFC as `IfcDoor` or `IfcWindow` with their openings. Lapin's own Door schedule and Window schedule list only
  Lapin's door and window types, not these.
- Lapin gives them no swing in plan; draw one as flat curves in the family.

## Lapin's own doors and windows

Select one: **Edit type…** opens its type (frame, sashes, glass, materials, size) for every one of it, and **New type of this
size** makes a type of the size it has. Width, height and sill are in Properties, and on handles in plan and 3D.

## Revit families (.rfa)

**Revit family…** in Studio > Parts, Open Revit in the BIM menu, File > Import and `ImportRVT` take a family file. It becomes a part: its
shape at the type it was saved at, its materials, its overall width, depth and height under Revit's own names, and its named types as sizes.
Importing it again changes the one that is there.

- Read by [RvtIO](https://github.com/IOExtend/RvtIO) (MIT), in the engine's module `revitfamily`; no Revit is needed.
- Files saved by Revit 2020 or later. Older ones have to be opened and saved in a newer Revit first.
- Revit's other parameters, formulas and constraints do not come; the message after the import names them. Neither do connectors,
  symbols, 2D lines and shapes that could not be read.
- Another type is the saved shape pulled to that type's sizes, not Revit's own calculation.
- A type catalogue (the `.txt` file of the same name beside the family) gives its types too.
- Tried on 67 public families (furniture, laboratory, plumbing, panels, a door) and Autodesk's sample family of 2024 and 2026.
- The legal risk stated for `.rvt` files in LAPIN.md holds here too: the format has no public specification.

## Revit libraries (whole packs)

A folder of Revit families, such as the library Revit has for India or the US, is added once and is then there for every project:

1. Get the pack. With Revit 2022 or later: in the Autodesk account, Revit > View details > Libraries, and run the file it downloads. Revit
   2021's and 2020's packs are listed on Autodesk's own "Revit 2021 Content" and "Revit 2020 Content" pages, one for each country. The
   setup puts them in `C:\ProgramData\Autodesk\RVT <year>`.
2. In BIM, **Library…** on the top bar, **Revit libraries**: press **Add** beside the one found on this PC, or **Add a folder…** for any other.
3. The families are then in BIM's own type lists (doors, windows, toilets, basins, sinks, furniture) and all of them under Studio >
   **Revit library…**, by kind, with the search above. Picking one reads it and puts it in hand. Under **Walls, floors and roofs of a
   template**, a click on a template (`.rte`) brings its types into the wall and floor tools.

- The folders are only listed; no family is copied, and one is in a project only once it is picked. A list of the folders is in
  `revit-libraries.txt` in the settings folder. `RevitLibrary "<folder>"`, `RevitLibrary List` and `RevitLibrary Remove "<folder>"` do the
  same from the command line and for AI apps; `bim.query('revitfamily.library', {search})` finds a family, `bim.revitfamily.import({path,
  storeyId, at})` places it, `bim.revitfamily.types({path})` brings a template's types.
- **Walls, pipes, conduits and cable trays are not family files in Revit.** They are in its templates. Wall types come from there with
  their layers, and floor and roof types where the reader gives their layers; pipe, conduit and tray types do not. BIM's own pipe,
  conduit and tray tools and the BIM library's Indian sizes are for those, and BIM makes their elbows and tees itself.
- A Revit fixture comes as a shape with its sizes, without its pipe and wire connections, so **Connect fixtures** does not see it. Use
  BIM's own fixture where it has to be piped.
- Some of a template's materials come under a general name (Steel, Insulation), as the reader gives no better one.
- Autodesk's packs come under Autodesk's terms. They are for people with a right to use them; do not pass the files on with a project.
- Tried with a folder laid out like Revit's, of 172 public families and one template from Revit 2026: 169 came in, the other three are flat
  profiles with no solid, and the template gave 22 wall types. **Autodesk's own packs have not been
  tried**: they could not be downloaded where this was built.

## Tests

`tests/test_bim_families.cpp`, `tests/test_bim_openings.cpp` and `tests/test_revit_libraries.cpp`; with a real engine through the "BIM add-on" workflow. Not tried on a PC.
