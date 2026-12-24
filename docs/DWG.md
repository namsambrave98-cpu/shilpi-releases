# Opening and saving DWG

DWG is a closed format. No free library is guaranteed to read or write every
drawing, so Shilpi says what it dropped and never overwrites the original
without keeping a copy beside it.

## Choices looked at (December 2026)

| Library | Licence | Reads | Writes | Fit |
|---|---|---|---|---|
| **ACadSharp** 3.8 (C#) | MIT | R14 to 2018 format | R14 to 2018 format | **Chosen.** Licence fits Apache-2.0. Active, 2.9 million NuGet downloads. |
| LibreDWG 0.13 (C) | GPL 3 or later | nearly all versions | R2000 and older by default; R2004 needs a patched build; R2007 not at all | Linking it would put the whole program under the GPL. Useful only as a separate tool. |
| acadrust 0.6 (Rust) | MPL 2.0 | R11/12 to 2018 format | R11/12 to 2018 format | Licence fits. Young; kept as the second choice and for cross-checking. |
| ODA Drawings SDK | paid membership, from US$3,000 for the first year | all | all | The right to ship it ends with the membership. Not free on many computers. |

## How it plugs in

`shilpi-dwg` is a small separate program built on ACadSharp (about 12 MB, no
.NET install needed). Shilpi runs it to turn a DWG into its own exchange file
and back. The core stays C++ and works without it, and a drawing that crashes
the converter cannot take the app down.

## Measured on four real drawings

A 2000, a 2007 and two 2018-format drawings, 51,093 objects in all: read,
written, read back and compared one by one (type, layer, colour, line type,
weight, geometry, text). The same library did the reading back, so this shows
nothing was lost in its own hands, not that GstarCAD accepts the file.

| Saved as | Objects back | Unchanged |
|---|---|---|
| 2018 format | 51,093 | 51,093 |
| 2013 format | 51,093 | 51,093 |
| 2007 format | 51,093 | 51,093 |
| 2000 format | 51,093 | 49,996 (true colours become the nearest index colour) |

The same drawings saved as DXF passed the ezdxf audit with no errors; one
spline in one drawing had to be dropped by it.

## Limits

- Save in the 2018 format. ACadSharp's issue 1323 reports that AutoCAD asks to
  recover files it wrote in the 2000, 2004, 2010 and 2013 formats, and opens
  its 2018 files cleanly.
- Not kept on save: per-scale views of annotative hatches and texts, sun,
  render and visual-style settings, detail and section view styles, and
  associativity links between dimensions and their geometry.
- Hatches follow the objects around them here, also those that already did so in
  the drawing. A hatch that was refilled is an ordinary one to other programs;
  what it follows is kept as Shilpi's own extra data.
- Tables: ACadSharp's issue 1321 reports that a DWG with a table object that
  it reads and writes back would not open in AutoCAD 2020. Shilpi will save tables as lines and text until that is fixed.
- Dimension breaks and the bend of a jogged radius are kept as Shilpi's own
  extra data on the dimension. Other programs show them through the dimension's
  picture, and lose them if they redraw it.
- Dimension settings a DWG has numbers for are written as such, in styles and on single dimensions; the rest
  (a mask behind the text, short triangles and the like) as Shilpi's own extra data. Untouched ones keep their numbers.
- An arc length dimension is saved as its picture, a block, since the library cannot write that kind.
- Transparency of objects and the colour behind a hatch are read and saved the way AutoCAD keeps them.
- A double line (MLINE) is saved as polylines.
- In DXF, an ordinate dimension drawn in a turned UCS loses that turn.
- Dynamic blocks keep their current shape but may lose their grips.
- 3D solids are carried as they are, not edited.
- Heights: objects are drawn flat, and those that lie above or below the paper
  keep their height in the file until they are edited or `FLATTEN` is used.
- Attached PDF pages are saved as PDF underlays. What clips them is lost in DXF.
- A view on a sheet that is no rectangle is saved with its outline as a clipped
  viewport. In DXF it becomes a rectangle again.
- Fields are saved as ordinary text that shows the last result, with the wording
  kept as Shilpi's own extra data. Other programs see the text and do not update it.
- Constraints and named sizes are kept as Shilpi's own record in the DWG. Other
  programs see only the geometry. DXF loses them.
- DXF files of the AutoCAD 12 kind leave out which class each value belongs to.
  The library then loses the middle of arcs and points of dimensions, so Shilpi
  puts them back (`tools/dwg/Program.cs`, checked by `check_dxf.py`).
- VBA and custom objects from add-ons are not run. AutoLISP is, by Shilpi itself.
