(Notes on what was seen on screen in the installed program. Later correction: the Priority list is Highest, High, Normal, Low, Lowest; sheet DXF import uses the same CAD File Importer.)

# Solid Edge 2D Nesting: UI reference for Design Studio's nesting screen

Studied 2026-12-24 on this PC. Version 2310 (build 224.00.00.6 x64), engine 3.6.2, .NET ribbon app, project files `.nfb`.
Screenshots are in `solidedge_nesting\`. Items marked (help) come from the program's help file and were not seen on screen.

## Window layout
- Title `untitled - Solid Edge 2D Nesting` (`*` when unsaved). Top left: Save and a quick-access drop-down. Top right: ribbon collapse and `?`.
- Ribbon tabs: **File, Parts, Sheets, Nesting, Export**. Blue status bar at the bottom.
- File page: Welcome, New, Open, Save, Save As, Preferences, Licensing, Updates, Technical Support, About Solid Edge 2D Nesting, Exit; Recent Files; "Getting Started (5 mins.)" video.

## Order of steps
Parts, then Sheets, then Nesting (Start / Stop), then Export.

## Parts tab
- Ribbon: **Switch To Detailed Grid** / **Switch To Standard Grid** | Import Parts: **Solid Edge, DXF/DWG, CSV, Shapes** | Edit Selected Parts: **Edit Quantity, Remove, Clone, Rotate/Mirror, Multiply Quantity** (detailed grid adds **Edit Rotation, Edit Tilt**) | Export: **CSV Part Data, Part DXFs**.
- Standard grid: Name, Dim X, Dim Y, Quantity, Preview.
- Detailed grid: Name, Dim X, Dim Y, Quantity, Allowed Rotation (90; list 0, 180, 90, Any), Tilt (0.0), Mirror (off), Priority (Normal), Preview. A "Filler Qty" column appears when a filler strategy is on (help).
- Under the grid: `Unique Parts = n`, `Total for Nesting = n`. Right side: large preview over a table Statistic / Unique / Total: Parts Selected, Area (mm²), Cut Distance (mm), No of Pierces, Cut Distance by Layer.
- Right-click: Import Parts, Clone Selected, Rotate/Mirror Selected, Delete Selected, Use as Sheet.
- Dialogs: Quantity Edit (Quantity, OK); Edit Allowed Rotation (Rotation °, OK); Tilt Edit (Tilt Allowance °, 0, OK); Modify Orientation (Rot. Increment 45.0°, Rotate <----, Rotate ---->, Flip Horizontal, Flip Vertical, preview, "n parts selected", OK); Quantity Multiply (Quantity, OK).
- Shapes, "Standard Parts": Rectangle (Name, X Dim, Y Dim, Quantity), Circle (Name, Radius, Quantity), Ring (Name, Outer Radius, Inner Radius, Quantity); Save Parts, Cancel.

## Import
- **DXF/DWG, "CAD File Importer"** (full screen): top left Import Cad Files, Remove Selected, Select All Files; file list with status colour; Drawing Units (mm), Drawing Scale (1:1), Apply; tabs Status Key (Info - Drawing Loaded, Success - All Geometry Used, Warning - Some Geometry Unused, Error - No Parts Found (Check Layers/Colors), Error - Drawing Failed to Load) and Global Settings (Default Naming: Text Label / FileName (help); Import Blocks Independently, on). Centre: Original CAD File preview over Layer/Color Assignments (bulb, colour, layer, line type, list Cut / Attach / Ignore). Right: Imported Parts preview over Parts Grid (Name, X Dim (mm), Y Dim (mm), Quantity, Use), Group Parts As Drawn, Deselect All. Bottom: Cancel, Submit. No parts appear until a layer is assigned.
- **CSV:** a file open dialog. Columns (help): Type (first), Name, Quantity, Rotation (-1 = Any), Tilt, CanMirror 0/1, Priority (2 = Normal, lower = higher), IsSheet 0/1, Value1, Value2. Types: File, Rectangle, Circle, Ring.
- **Solid Edge:** here only the message "Solid Edge must be installed to import Solid Edge files." Needs .asm/.par/.psm with flat patterns (help).

## Sheets tab
- Create: **Create Sheet, DXF/DWG** (same importer) | Selected Sheets: **Edit Sheet, Remove**.
- Columns: Name, X Dim, Y Dim, Quantity, Priority (Normal), Preview. Default name is `2440x1220`.
- Right-click: Edit Sheet, Rotate 90°, Create Sheet, Import Sheets, Delete Selected, Use as Part.
- "Add Sheets": Choose Standard Sheet Sizes (empty here) with **Edit Standard Sheet Sizes** (Sheet Length, Sheet Width; Save, Cancel); Add a Custom Sheet Size: Length (mm), Width (mm), Quantity (100); OK, Cancel.
- "Sheet Dimensions" (edit): Length, Width, Sheet Name (optional); OK, Cancel.

## Nesting tab
| Group | Controls (defaults) |
|---|---|
| Nesting | Start, Stop, timer, Fixed Run (on) 00h:10m |
| Part Rotation (standard grid only, help) | Rotation (90; list 0, 180, 90, Any), Tilt (+/-)° (0.0), Mirror Allowed (off) |
| Spacing | Part Spacing (5.000) |
| Sheet Edge Spacing | Uniform (on), Top, Left, Right, Bottom (10.000) |
| Nesting Direction | arrow dial and value (0) |
| Nesting Repeats | Best Efficiency (on), Balanced Repeats, Prefer Repeats |
| Costing | Estimate Material Cost (opens only once there is a result) |

## Result view
- Results table: Rank, Length, Util (%), Parts Nested ("12 of 12"), Extras, Sheets, Nests, Time.
- Under it: Auto-Select Best Result (on), Show Unique Nests Only (on).
- Info tree: `Nest 1 (x1): '2440x1220' (29.93% / 77.64%, 941mm)` = whole sheet / up to the end of the nest, then `'disc' x 4` and so on; a "Placed Parts" node.
- Graph: utilisation against time.
- Current Layout: blue sheet, red parts, large `x1` repeat count. Right-click: Reset View. Pan with middle button, zoom with wheel (help).
- While running: timer counts down, status "Looking for improvements", Start greyed, Stop red.
- Estimate Material Cost: Cost per m² (₹), Nested m², Estimated Material Cost, OK.

## Export tab
- **Solid Edge:** here only "Solid Edge must be installed to export files to Solid Edge."
- **DXF/DWG, "Export Nest":** Parts on Single Layer (off), Parts Layer Name (--NestedParts--), Nest Orientation (0°; 90, 180, 270), Add Part Labels (off), Add Nest Statistics (off), Yes, Output Sheets (on), Sheet Layer Name (sheet), Output to Single File (on) / Multiple Files, Export Using (Polylines; Basic Lines/Arcs), Export Parts as Blocks, Export Nests as Blocks, Remove Common Edges (all off), Outers / Inners (Counter-Clockwise; Clockwise), Inches / Millimeters (on), DXF Version (AutoCAD 2000/2002; R10 to 2018), Show Preview, page arrows, Export, Cancel. File name gets ` x1 (2440x1220)` added. Parts stayed on layer 0, sheet on layer `sheet`.
- **Summary Report:** file path and time; Job Summary (No. of Nests, No. of Sheets, Parts Nested, Nesting Efficiency, Sheet Utilization, Extras Nested, Area (Sheets), Area (Parts)); Sheet Requirements (Sheet Name, Qty Needed, X Dim, Y Dim, Area); Parts List (Nested Part Name, Nested Qty, Req Qty, Diff To Req, X Dim, Y Dim, Area).
- **Detailed Report:** page per nest: Nest No, Quantity, Sheet, Sheet Dims, Nest Length, Sheet Area, Total Part Area, Nest Efficiency, Sheet Utilization, Parts Nested; drawing with ID tags; table ID, Preview, Part Name, Width, Length, Cut Length, Area, Qty in Nest, Prod by Nest, Total in Job.
- Report Viewer: page arrows, print layout, page setup, print, zoom (Page width, Whole page, 500 to 25%), save as PDF, CSV, Excel 97-2003, RTF, TIFF, Web Archive; Show File Path. Detailed adds Part Label (None, ID Number, Part Name), Full Page Nest, Use Original Colors.

## Part exports
- **CSV Part Data:** `Name,Dim X,Dim Y,Area,Cut Distance,Entry Points,Quantity`.
- **Part DXFs, "Export Part(s)":** Export Using, Outers, Inners, DXF Version, Inches / Millimeters, Files list, preview, Export, Cancel.

## Preferences
- Units: Length Millimeters (selected) / Inches; Area Meters / Millimeters (selected).
- Filler Parts Strategy: Do not use (selected), Fill nest, Fill sheet.
- Default Part Rotations: 0° only (as drawn), 180° incremental, 90° incremental, Any angle (all on); Default 90; OK only.
- CAD View: Move Work (selected) / Move Camera. Run Program with Lower CPU Priority (off).
- Managed Remnants: Use Managed Remnants (off); greyed while off: Root Folder, Select Root Folder Location, Minimum Remnant Dimension, Minimum Remnant Area, Custom Trim Distance, Only Assess Last Sheet (on), Output Remnants in Exported Nests.
- Solid Edge Importer: Report files with no flat patterns (on), Save import logs (on), Log File Location, Select Log File Location.

## Not covered
- Priority drop-down entries (the list would not capture). (help) lower number = higher priority, 2 = Normal.
- Importer after assigning a layer (not done, so the saved layer assignments stay as they were). Legacy 3-step importer not shown.
- Solid Edge import and export (Solid Edge not installed). Licensing, Updates, Technical Support not opened.
- Clone and Remove not exercised.
- Command line (help): -p, -s, -n {partgap}:{edgegap}:{rotation}:{canmirror}:{tilt}, -e, -c time:efficiency, -i, -a, -o, -q.
