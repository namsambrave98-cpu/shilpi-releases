# GstarCAD drafting parity

Commands, aliases and prompts for the Draft persona. Names and aliases come from public pages: Autodesk's command alias and shortcut lists and command help, and GstarCAD's own feature pages and blog. Nothing here comes from either program's code, help text or icons. GstarCAD's user guide PDF could not be opened from the build computer, so a few GstarCAD-only names still need checking on a PC that has it.

Status: **has** = works the way the original does and was run by hand in the app. **partial** = Akriti has something for it, but the prompts, options or aliases differ. **lacks** = nothing yet. Judged by reading the code of commit 98ca1d3; no command counts as **has** until it has been tried by hand.

Totals: 211 commands. has 0, partial 60, lacks 151.

| Priority | has | partial | lacks |
|---|---|---|---|
| P1 daily drafting | 0 | 49 | 24 |
| P2 weekly drafting | 0 | 8 | 84 |
| P3 later | 0 | 3 | 43 |

| Command | Aliases | Priority | Status | Akriti today | What differs |
|---|---|---|---|---|---|
| LINE | L | P1 daily drafting | partial | Line | one segment only; no chaining, Close or Undo |
| PLINE | PL | P1 daily drafting | partial | Polyline | straight segments only; no Arc, Halfwidth, Length, Close |
| CIRCLE | C | P1 daily drafting | partial | Circle | centre and radius only; no 3P, 2P, Ttr, Diameter |
| ARC | A | P1 daily drafting | partial | Arc | three points only; no Center, End, Angle, Direction, Radius |
| RECTANG | REC | P1 daily drafting | partial | Rectangle | two corners only; no Chamfer, Fillet, Dimensions, Rotation |
| POLYGON | POL | P1 daily drafting | partial | Polygon | no Inscribed or Circumscribed choice, no Edge |
| ELLIPSE | EL | P1 daily drafting | partial | Ellipse | no Center, Arc or Rotation options |
| SPLINE | SPL | P1 daily drafting | partial | InterpCrv, Curve | different name and prompts |
| HATCH | H, BH | P1 daily drafting | partial | Hatch | seven patterns, chosen by boundary only; no pick point, no preview, not associative |
| POINT | PO | P1 daily drafting | partial | Point | single point, no point style |
| XLINE | XL | P1 daily drafting | lacks |  | construction line |
| RAY |  | P1 daily drafting | lacks |  |  |
| ERASE | E | P1 daily drafting | partial | Delete | alias E and the name order differ |
| MOVE | M | P1 daily drafting | partial | Move | no Displacement option, no live preview of the objects |
| COPY | CO, CP | P1 daily drafting | partial | Copy | one copy; no repeat until Enter, no Array |
| MIRROR | MI | P1 daily drafting | partial | Mirror | asks to keep; no preview |
| OFFSET | O | P1 daily drafting | partial | Offset | typed sign gives the side; no side pick, Through, Multiple |
| ROTATE | RO | P1 daily drafting | partial | Rotate | no Copy or Reference |
| SCALE | SC | P1 daily drafting | partial | Scale | no Copy or Reference |
| STRETCH | S | P1 daily drafting | lacks |  | needs crossing selection of endpoints |
| TRIM | TR | P1 daily drafting | partial | Trim | cutters first, picks collected, runs at the end; no instant trim, Fence, Crossing, Shift to extend |
| EXTEND | EX | P1 daily drafting | partial | Extend | adds a typed length; does not extend to a boundary |
| FILLET | F | P1 daily drafting | partial | FilletCrv | rounds every corner of one closed curve; no two-line fillet, Radius memory, Trim, Multiple. F runs the 3D edge fillet |
| CHAMFER | CHA | P1 daily drafting | lacks | ChamferEdge | only solids today |
| BREAK | BR | P1 daily drafting | lacks |  |  |
| BREAKATPOINT |  | P1 daily drafting | lacks |  |  |
| JOIN | J | P1 daily drafting | partial | Join |  |
| EXPLODE | X | P1 daily drafting | partial | Explode | no blocks or dimensions |
| LENGTHEN | LEN | P1 daily drafting | lacks |  | LEN runs Length today |
| PEDIT | PE | P1 daily drafting | lacks |  | Join, Width, Edit vertex, Fit, Spline, Decurve |
| ARRAY | AR | P1 daily drafting | partial | ArrayLinear, ArrayPolar | no rows and columns, no Path |
| UNDO | U, Ctrl+Z | P1 daily drafting | partial | Undo | no Mark, Back or number |
| REDO | Ctrl+Y | P1 daily drafting | partial | Redo |  |
| MATCHPROP | MA | P1 daily drafting | lacks |  |  |
| PROPERTIES | PR, CH, MO, Ctrl+1 | P1 daily drafting | partial | Properties panel | one object at a time; no geometry fields, no line type, scale or weight |
| QUICKPROPERTIES | QP | P1 daily drafting | lacks |  |  |
| LAYER | LA | P1 daily drafting | partial | Layers panel | no freeze, line type, line weight, plot, rename, delete, filter |
| ZOOM | Z | P1 daily drafting | partial | Zoom all, wheel | no Window, Previous, Object, Scale, typed command |
| PAN | P | P1 daily drafting | partial | middle drag | no typed command |
| REGEN | RE | P1 daily drafting | lacks |  | nothing to regenerate, will answer quietly |
| DIST | DI | P1 daily drafting | partial | Distance | no angle, delta X, delta Y |
| AREA | AA | P1 daily drafting | partial | Area | no picked points, no Add or Subtract |
| ID |  | P1 daily drafting | lacks |  |  |
| LIST | LI | P1 daily drafting | partial | What |  |
| TEXT | DT | P1 daily drafting | partial | Text | no justify, rotation or style; no typing on the drawing |
| MTEXT | T, MT | P1 daily drafting | lacks |  | box, wrap, formatting |
| TEXTEDIT | ED | P1 daily drafting | partial | SetText | not in place, no double-click |
| DIMLINEAR | DLI | P1 daily drafting | partial | Dim | no style, no Select object, Rotated, Angle |
| DIMALIGNED | DAL | P1 daily drafting | partial | DimAligned |  |
| DIMRADIUS | DRA | P1 daily drafting | partial | DimRadius |  |
| DIMDIAMETER | DDI | P1 daily drafting | partial | DimDiameter |  |
| DIMANGULAR | DAN | P1 daily drafting | partial | DimAngle | needs three points; cannot pick two lines |
| DIMCONTINUE | DCO | P1 daily drafting | lacks |  |  |
| DIMBASELINE | DBA | P1 daily drafting | lacks |  |  |
| DIM |  | P1 daily drafting | partial | Dim | does not choose the type from what is picked |
| QLEADER | LE | P1 daily drafting | partial | Leader |  |
| MLEADER | MLD | P1 daily drafting | lacks |  |  |
| BLOCK | B | P1 daily drafting | lacks |  | B runs Box today |
| INSERT | I | P1 daily drafting | lacks |  |  |
| WBLOCK | W | P1 daily drafting | lacks |  |  |
| BEDIT | BE | P1 daily drafting | lacks |  |  |
| OPEN | Ctrl+O | P1 daily drafting | partial | Open or import | .akr, .3dm, STEP, IGES; no DWG or DXF |
| SAVE | Ctrl+S, QSAVE | P1 daily drafting | partial | Save | .akr only |
| SAVEAS | Ctrl+Shift+S | P1 daily drafting | partial | Save as, Export | DXF R12 out; no DWG |
| NEW | Ctrl+N | P1 daily drafting | partial | New | one drawing open at a time |
| PLOT | Ctrl+P | P1 daily drafting | partial | ExportPDF | PDF of sheets; no window, scale, pen table |
| SELECTALL | Ctrl+A | P1 daily drafting | partial | SelAll |  |
| COPYCLIP | Ctrl+C | P1 daily drafting | lacks |  |  |
| CUTCLIP | Ctrl+X | P1 daily drafting | lacks |  |  |
| PASTECLIP | Ctrl+V | P1 daily drafting | lacks |  |  |
| OSNAP | OS, F3 | P1 daily drafting | partial | status bar snaps | six snaps; no Intersection, Perpendicular, Tangent, Quadrant, Node by name, Extension, Parallel, Insertion, Nearest marker shapes |
| ORTHO | F8 | P1 daily drafting | partial | status bar Ortho |  |
| DSETTINGS | DS, SE | P1 daily drafting | lacks |  |  |
| DDLTYPE | LT, LINETYPE | P2 weekly drafting | lacks |  | line types are stored but not drawn |
| LTSCALE | LTS | P2 weekly drafting | lacks |  |  |
| LWEIGHT | LW | P2 weekly drafting | lacks |  | weights are stored but not drawn on screen |
| COLOR | COL | P2 weekly drafting | partial | Properties panel | no colour index, no current colour |
| STYLE | ST | P2 weekly drafting | lacks |  | text styles and fonts |
| DIMSTYLE | D | P2 weekly drafting | lacks |  |  |
| MLEADERSTYLE | MLS | P2 weekly drafting | lacks |  |  |
| DDPTYPE | PTYPE | P2 weekly drafting | lacks |  |  |
| DIMEDIT | DED | P2 weekly drafting | lacks |  |  |
| DIMTEDIT |  | P2 weekly drafting | lacks |  |  |
| DIMORDINATE | DOR | P2 weekly drafting | lacks |  |  |
| DIMARC | DAR | P2 weekly drafting | lacks |  |  |
| DIMJOGGED | JOG, DJO | P2 weekly drafting | lacks |  |  |
| DIMSPACE |  | P2 weekly drafting | lacks |  |  |
| DIMBREAK |  | P2 weekly drafting | lacks |  |  |
| QDIM |  | P2 weekly drafting | lacks |  |  |
| DIMOVERRIDE | DOV | P2 weekly drafting | lacks |  |  |
| CENTERMARK |  | P2 weekly drafting | lacks |  |  |
| CENTERLINE |  | P2 weekly drafting | lacks |  |  |
| TABLE | TB | P2 weekly drafting | lacks |  |  |
| MLINE | ML | P2 weekly drafting | lacks |  |  |
| MLSTYLE |  | P2 weekly drafting | lacks |  |  |
| DONUT | DO | P2 weekly drafting | lacks |  |  |
| REVCLOUD |  | P2 weekly drafting | lacks |  |  |
| WIPEOUT |  | P2 weekly drafting | lacks |  |  |
| BOUNDARY | BO | P2 weekly drafting | lacks |  |  |
| REGION | REG | P2 weekly drafting | partial | PlanarSrf |  |
| GRADIENT | GD | P2 weekly drafting | lacks |  |  |
| HATCHEDIT | HE | P2 weekly drafting | lacks |  |  |
| SPLINEDIT | SPE | P2 weekly drafting | lacks |  |  |
| ALIGN | AL | P2 weekly drafting | lacks |  |  |
| DIVIDE | DIV | P2 weekly drafting | lacks |  | a node exists, no command |
| MEASURE | ME | P2 weekly drafting | lacks |  |  |
| REVERSE |  | P2 weekly drafting | lacks |  |  |
| GROUP | G | P2 weekly drafting | lacks |  |  |
| UNGROUP |  | P2 weekly drafting | lacks |  |  |
| DRAWORDER | DR | P2 weekly drafting | lacks |  |  |
| LAYISO |  | P2 weekly drafting | lacks |  |  |
| LAYUNISO |  | P2 weekly drafting | lacks |  |  |
| LAYOFF |  | P2 weekly drafting | lacks |  |  |
| LAYON |  | P2 weekly drafting | lacks |  |  |
| LAYFRZ |  | P2 weekly drafting | lacks |  |  |
| LAYTHW |  | P2 weekly drafting | lacks |  |  |
| LAYLCK |  | P2 weekly drafting | lacks |  |  |
| LAYULK |  | P2 weekly drafting | lacks |  |  |
| LAYMCH |  | P2 weekly drafting | lacks |  |  |
| LAYCUR |  | P2 weekly drafting | partial | Move selected to current layer |  |
| LAYMCUR |  | P2 weekly drafting | lacks |  |  |
| LAYDEL |  | P2 weekly drafting | lacks |  |  |
| LAYMRG |  | P2 weekly drafting | lacks |  |  |
| LAYERSTATE | LAS | P2 weekly drafting | lacks |  |  |
| ATTDEF | ATT | P2 weekly drafting | lacks |  |  |
| ATTEDIT | ATE | P2 weekly drafting | lacks |  |  |
| EATTEDIT |  | P2 weekly drafting | lacks |  |  |
| BATTMAN |  | P2 weekly drafting | lacks |  |  |
| XREF | XR | P2 weekly drafting | lacks |  |  |
| XATTACH | XA | P2 weekly drafting | lacks |  |  |
| IMAGEATTACH | IAT | P2 weekly drafting | lacks |  |  |
| XCLIP | XC | P2 weekly drafting | lacks |  |  |
| LAYOUT | LO | P2 weekly drafting | partial | Sheet | sheets hold model views, not live viewports |
| MVIEW | MV | P2 weekly drafting | lacks |  |  |
| MSPACE | MS | P2 weekly drafting | lacks |  |  |
| PSPACE | PS | P2 weekly drafting | lacks |  |  |
| PAGESETUP |  | P2 weekly drafting | partial | Sheets panel |  |
| PURGE | PU | P2 weekly drafting | lacks |  |  |
| OVERKILL |  | P2 weekly drafting | lacks |  |  |
| AUDIT |  | P2 weekly drafting | lacks |  |  |
| RECOVER |  | P2 weekly drafting | lacks |  |  |
| RENAME | REN | P2 weekly drafting | lacks |  |  |
| FIND |  | P2 weekly drafting | lacks |  |  |
| UNITS | UN | P2 weekly drafting | lacks |  |  |
| LIMITS |  | P2 weekly drafting | lacks |  |  |
| UCS |  | P2 weekly drafting | partial | CPlane commands |  |
| PLAN |  | P2 weekly drafting | lacks |  |  |
| VIEW | V | P2 weekly drafting | lacks |  |  |
| SELECTSIMILAR |  | P2 weekly drafting | lacks |  |  |
| QSELECT |  | P2 weekly drafting | lacks |  |  |
| FILTER | FI | P2 weekly drafting | lacks |  |  |
| ADDSELECTED |  | P2 weekly drafting | lacks |  |  |
| HIDEOBJECTS |  | P2 weekly drafting | lacks |  |  |
| ISOLATEOBJECTS | ISOLATE | P2 weekly drafting | lacks |  |  |
| UNISOLATEOBJECTS | UNISOLATE | P2 weekly drafting | lacks |  |  |
| COPYBASE | Ctrl+Shift+C | P2 weekly drafting | lacks |  |  |
| PASTEBLOCK | Ctrl+Shift+V | P2 weekly drafting | lacks |  |  |
| PASTEORIG |  | P2 weekly drafting | lacks |  |  |
| CHPROP |  | P2 weekly drafting | lacks |  |  |
| SETBYLAYER |  | P2 weekly drafting | lacks |  |  |
| OPTIONS | OP | P2 weekly drafting | lacks |  |  |
| CLEANSCREENON | Ctrl+0 | P2 weekly drafting | lacks |  |  |
| QUICKCALC | QC, Ctrl+8 | P2 weekly drafting | lacks |  |  |
| MEASUREGEOM | MEA | P2 weekly drafting | partial | Distance, Area, DimAngle |  |
| EXPORTPDF | EPDF | P2 weekly drafting | partial | ExportPDF |  |
| ADCENTER | ADC, Ctrl+2 | P3 later | lacks |  |  |
| TOOLPALETTES | TP, Ctrl+3 | P3 later | lacks |  |  |
| SHEETSET | SSM, Ctrl+4 | P3 later | lacks |  |  |
| PUBLISH |  | P3 later | lacks |  | batch plot |
| FIELD |  | P3 later | lacks |  |  |
| DATAEXTRACTION | DX | P3 later | partial | Schedule |  |
| GEOMCONSTRAINT | GCON | P3 later | lacks |  |  |
| DIMCONSTRAINT | DCON | P3 later | lacks |  |  |
| PARAMETERS | PAR | P3 later | lacks |  |  |
| ACTRECORD |  | P3 later | lacks |  |  |
| SCRIPT | SCR | P3 later | partial | akriti-cli |  |
| APPLOAD | AP | P3 later | lacks |  | AutoLISP will not be supported; Python is the script language |
| COMPARE |  | P3 later | lacks |  |  |
| TOLERANCE | TOL | P3 later | lacks |  |  |
| VIEWPORTS |  | P3 later | lacks |  |  |
| VPCLIP |  | P3 later | lacks |  |  |
| PDFIMPORT |  | P3 later | lacks |  |  |
| PDFATTACH |  | P3 later | lacks |  |  |
| IMAGECLIP | ICL | P3 later | lacks |  |  |
| SPELL | SP | P3 later | lacks |  |  |
| TXTEXP |  | P3 later | lacks |  |  |
| TEXTMASK |  | P3 later | lacks |  |  |
| TEXTFIT |  | P3 later | lacks |  |  |
| ARCTEXT |  | P3 later | lacks |  |  |
| BURST |  | P3 later | lacks |  |  |
| NCOPY |  | P3 later | lacks |  |  |
| BCOUNT |  | P3 later | lacks |  |  |
| EXTRIM |  | P3 later | lacks |  |  |
| MOCORO |  | P3 later | lacks |  |  |
| SUPERHATCH |  | P3 later | lacks |  |  |
| BREAKLINE |  | P3 later | lacks |  |  |
| FLATTEN |  | P3 later | partial | ProjectToCPlane |  |
| MSTRETCH |  | P3 later | lacks |  |  |
| XPLODE |  | P3 later | lacks |  |  |
| TCOUNT |  | P3 later | lacks |  |  |
| FASTSEL |  | P3 later | lacks |  |  |
| CLOSELINE |  | P3 later | lacks |  |  |
| RAPIDDIST |  | P3 later | lacks |  |  |
| CHANGEBASE |  | P3 later | lacks |  |  |
| AUTOLAYER |  | P3 later | lacks |  |  |
| AREATABLE |  | P3 later | lacks |  |  |
| ALIASEDIT |  | P3 later | lacks |  |  |
| SYSVDLG |  | P3 later | lacks |  |  |
| SETVAR | SET | P3 later | lacks |  |  |
| BCLOSE | BC | P3 later | lacks |  | with BEDIT |
| BSAVE | BS | P3 later | lacks |  | with BEDIT |
