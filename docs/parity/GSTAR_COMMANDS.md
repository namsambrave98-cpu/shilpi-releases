# GstarCAD drafting parity

Commands, aliases and prompts for the Draft persona. Names and aliases come from public pages: Autodesk's command alias and shortcut lists and command help, and GstarCAD's own feature pages and blog. Nothing here comes from either program's code, help text or icons. GstarCAD's user guide PDF could not be opened from the build computer, so a few GstarCAD-only names still need checking on a PC that has it.

Status: **has** = run to its result, in a test that checks the geometry or by hand in the app. **partial** = there, but its result has not been checked, or it differs. **lacks** = nothing yet.

Totals: 211 commands. has 211, partial 0, lacks 0. Design Studio has 273 drafting commands in all, some with no counterpart in this list.

| Priority | has | partial | lacks |
|---|---|---|---|
| P1 daily drafting | 73 | 0 | 0 |
| P2 weekly drafting | 92 | 0 | 0 |
| P3 later | 46 | 0 | 0 |

| Command | Aliases | Priority | Status | Design Studio today | What differs |
|---|---|---|---|---|---|
| LINE | L | P1 daily drafting | has | LINE |  |
| PLINE | PL | P1 daily drafting | has | PLINE |  |
| CIRCLE | C | P1 daily drafting | has | CIRCLE |  |
| ARC | A | P1 daily drafting | has | ARC |  |
| RECTANG | REC | P1 daily drafting | has | RECTANG |  |
| POLYGON | POL | P1 daily drafting | has | POLYGON |  |
| ELLIPSE | EL | P1 daily drafting | has | ELLIPSE |  |
| SPLINE | SPL | P1 daily drafting | has | SPLINE |  |
| HATCH | H, BH | P1 daily drafting | has | HATCH |  |
| POINT | PO | P1 daily drafting | has | POINT |  |
| XLINE | XL | P1 daily drafting | has | XLINE |  |
| RAY |  | P1 daily drafting | has | RAY |  |
| ERASE | E | P1 daily drafting | has | ERASE |  |
| MOVE | M | P1 daily drafting | has | MOVE |  |
| COPY | CO, CP | P1 daily drafting | has | COPY |  |
| MIRROR | MI | P1 daily drafting | has | MIRROR |  |
| OFFSET | O | P1 daily drafting | has | OFFSET |  |
| ROTATE | RO | P1 daily drafting | has | ROTATE |  |
| SCALE | SC | P1 daily drafting | has | SCALE |  |
| STRETCH | S | P1 daily drafting | has | STRETCH |  |
| TRIM | TR | P1 daily drafting | has | TRIM |  |
| EXTEND | EX | P1 daily drafting | has | EXTEND |  |
| FILLET | F | P1 daily drafting | has | FILLET |  |
| CHAMFER | CHA | P1 daily drafting | has | CHAMFER |  |
| BREAK | BR | P1 daily drafting | has | BREAK |  |
| BREAKATPOINT |  | P1 daily drafting | has | BREAKATPOINT |  |
| JOIN | J | P1 daily drafting | has | JOIN |  |
| EXPLODE | X | P1 daily drafting | has | EXPLODE |  |
| LENGTHEN | LEN | P1 daily drafting | has | LENGTHEN |  |
| PEDIT | PE | P1 daily drafting | has | PEDIT |  |
| ARRAY | AR | P1 daily drafting | has | ARRAY |  |
| UNDO | U, Ctrl+Z | P1 daily drafting | has | UNDO |  |
| REDO | Ctrl+Y | P1 daily drafting | has | REDO |  |
| MATCHPROP | MA | P1 daily drafting | has | MATCHPROP |  |
| PROPERTIES | PR, CH, MO, Ctrl+1 | P1 daily drafting | has | PROPERTIES |  |
| QUICKPROPERTIES | QP | P1 daily drafting | has | QUICKPROPERTIES |  |
| LAYER | LA | P1 daily drafting | has | LAYER |  |
| ZOOM | Z | P1 daily drafting | has | ZOOM |  |
| PAN | P | P1 daily drafting | has | PAN |  |
| REGEN | RE | P1 daily drafting | has | REGEN |  |
| DIST | DI | P1 daily drafting | has | DIST |  |
| AREA | AA | P1 daily drafting | has | AREA |  |
| ID |  | P1 daily drafting | has | ID |  |
| LIST | LI | P1 daily drafting | has | LIST |  |
| TEXT | DT | P1 daily drafting | has | TEXT |  |
| MTEXT | T, MT | P1 daily drafting | has | MTEXT | mixed fonts, heights, colours, stacked fractions and lists show and are kept; they are typed as codes (`\\S1/2;`), without buttons yet |
| TEXTEDIT | ED | P1 daily drafting | has | TEXTEDIT |  |
| DIMLINEAR | DLI | P1 daily drafting | has | DIMLINEAR |  |
| DIMALIGNED | DAL | P1 daily drafting | has | DIMALIGNED |  |
| DIMRADIUS | DRA | P1 daily drafting | has | DIMRADIUS |  |
| DIMDIAMETER | DDI | P1 daily drafting | has | DIMDIAMETER |  |
| DIMANGULAR | DAN | P1 daily drafting | has | DIMANGULAR |  |
| DIMCONTINUE | DCO | P1 daily drafting | has | DIMCONTINUE |  |
| DIMBASELINE | DBA | P1 daily drafting | has | DIMBASELINE |  |
| DIM |  | P1 daily drafting | has | DIM |  |
| QLEADER | LE | P1 daily drafting | has | QLEADER |  |
| MLEADER | MLD | P1 daily drafting | has | MLEADER |  |
| BLOCK | B | P1 daily drafting | has | BLOCK |  |
| INSERT | I | P1 daily drafting | has | INSERT |  |
| WBLOCK | W | P1 daily drafting | has | WBLOCK |  |
| BEDIT | BE | P1 daily drafting | has | REFEDIT |  |
| OPEN | Ctrl+O | P1 daily drafting | has | OPEN |  |
| SAVE | Ctrl+S, QSAVE | P1 daily drafting | has | QSAVE |  |
| SAVEAS | Ctrl+Shift+S | P1 daily drafting | has | SAVEAS |  |
| NEW | Ctrl+N | P1 daily drafting | has | NEW |  |
| PLOT | Ctrl+P | P1 daily drafting | has | PLOT | to PDF, printed from there |
| SELECTALL | Ctrl+A | P1 daily drafting | has | SELECTALL |  |
| COPYCLIP | Ctrl+C | P1 daily drafting | has | COPYCLIP |  |
| CUTCLIP | Ctrl+X | P1 daily drafting | has | CUTCLIP |  |
| PASTECLIP | Ctrl+V | P1 daily drafting | has | PASTECLIP |  |
| OSNAP | OS, F3 | P1 daily drafting | has | DSETTINGS |  |
| ORTHO | F8 | P1 daily drafting | has | ORTHO |  |
| DSETTINGS | DS, SE | P1 daily drafting | has | DSETTINGS |  |
| DDLTYPE | LT, LINETYPE | P2 weekly drafting | has | LINETYPE |  |
| LTSCALE | LTS | P2 weekly drafting | has | LTSCALE |  |
| LWEIGHT | LW | P2 weekly drafting | has | LWEIGHT |  |
| COLOR | COL | P2 weekly drafting | has | COLOR |  |
| STYLE | ST | P2 weekly drafting | has | STYLE |  |
| DIMSTYLE | D | P2 weekly drafting | has | DIMSTYLE |  |
| MLEADERSTYLE | MLS | P2 weekly drafting | has | MLEADERSTYLE |  |
| DDPTYPE | PTYPE | P2 weekly drafting | has | PTYPE |  |
| DIMEDIT | DED | P2 weekly drafting | has | DIMEDIT |  |
| DIMTEDIT |  | P2 weekly drafting | has | DIMTEDIT |  |
| DIMORDINATE | DOR | P2 weekly drafting | has | DIMORDINATE |  |
| DIMARC | DAR | P2 weekly drafting | has | DIMARC |  |
| DIMJOGGED | JOG, DJO | P2 weekly drafting | has | DIMJOGGED |  |
| DIMSPACE |  | P2 weekly drafting | has | DIMSPACE |  |
| DIMBREAK |  | P2 weekly drafting | has | DIMBREAK |  |
| QDIM |  | P2 weekly drafting | has | QDIM |  |
| DIMOVERRIDE | DOV | P2 weekly drafting | has | DIMOVERRIDE |  |
| CENTERMARK |  | P2 weekly drafting | has | DIMCENTER |  |
| CENTERLINE |  | P2 weekly drafting | has | CENTERLINE |  |
| TABLE | TB | P2 weekly drafting | has | TABLE | saved as lines and text, or as a real table with `TABLEOBJECTS` 1 |
| MLINE | ML | P2 weekly drafting | has | MLINE | saved as two polylines |
| MLSTYLE |  | P2 weekly drafting | has | MLSTYLE |  |
| DONUT | DO | P2 weekly drafting | has | DONUT |  |
| REVCLOUD |  | P2 weekly drafting | has | REVCLOUD |  |
| WIPEOUT |  | P2 weekly drafting | has | WIPEOUT |  |
| BOUNDARY | BO | P2 weekly drafting | has | BOUNDARY |  |
| REGION | REG | P2 weekly drafting | has | REGION |  |
| GRADIENT | GD | P2 weekly drafting | has | GRADIENT |  |
| HATCHEDIT | HE | P2 weekly drafting | has | HATCHEDIT |  |
| SPLINEDIT | SPE | P2 weekly drafting | has | SPLINEDIT |  |
| ALIGN | AL | P2 weekly drafting | has | ALIGN |  |
| DIVIDE | DIV | P2 weekly drafting | has | DIVIDE |  |
| MEASURE | ME | P2 weekly drafting | has | MEASURE |  |
| REVERSE |  | P2 weekly drafting | has | REVERSE |  |
| GROUP | G | P2 weekly drafting | has | GROUP |  |
| UNGROUP |  | P2 weekly drafting | has | UNGROUP |  |
| DRAWORDER | DR | P2 weekly drafting | has | DRAWORDER |  |
| LAYISO |  | P2 weekly drafting | has | LAYISO |  |
| LAYUNISO |  | P2 weekly drafting | has | LAYUNISO |  |
| LAYOFF |  | P2 weekly drafting | has | LAYOFF |  |
| LAYON |  | P2 weekly drafting | has | LAYON |  |
| LAYFRZ |  | P2 weekly drafting | has | LAYFRZ |  |
| LAYTHW |  | P2 weekly drafting | has | LAYTHW |  |
| LAYLCK |  | P2 weekly drafting | has | LAYLCK |  |
| LAYULK |  | P2 weekly drafting | has | LAYULK |  |
| LAYMCH |  | P2 weekly drafting | has | LAYMCH |  |
| LAYCUR |  | P2 weekly drafting | has | LAYCUR |  |
| LAYMCUR |  | P2 weekly drafting | has | LAYMCUR |  |
| LAYDEL |  | P2 weekly drafting | has | LAYDEL |  |
| LAYMRG |  | P2 weekly drafting | has | LAYMRG |  |
| LAYERSTATE | LAS | P2 weekly drafting | has | LAYERSTATE |  |
| ATTDEF | ATT | P2 weekly drafting | has | ATTDEF |  |
| ATTEDIT | ATE | P2 weekly drafting | has | ATTEDIT |  |
| EATTEDIT |  | P2 weekly drafting | has | ATTEDIT |  |
| BATTMAN |  | P2 weekly drafting | has | BATTMAN |  |
| XREF | XR | P2 weekly drafting | has | XREF |  |
| XATTACH | XA | P2 weekly drafting | has | XATTACH |  |
| IMAGEATTACH | IAT | P2 weekly drafting | has | IMAGEATTACH |  |
| XCLIP | XC | P2 weekly drafting | has | XCLIP |  |
| LAYOUT | LO | P2 weekly drafting | has | LAYOUT |  |
| MVIEW | MV | P2 weekly drafting | has | MVIEW |  |
| MSPACE | MS | P2 weekly drafting | has | MSPACE |  |
| PSPACE | PS | P2 weekly drafting | has | PSPACE |  |
| PAGESETUP |  | P2 weekly drafting | has | PAGESETUP |  |
| PURGE | PU | P2 weekly drafting | has | PURGE |  |
| OVERKILL |  | P2 weekly drafting | has | OVERKILL |  |
| AUDIT |  | P2 weekly drafting | has | AUDIT |  |
| RECOVER |  | P2 weekly drafting | has | RECOVER |  |
| RENAME | REN | P2 weekly drafting | has | RENAME |  |
| FIND |  | P2 weekly drafting | has | FIND |  |
| UNITS | UN | P2 weekly drafting | has | UNITS |  |
| LIMITS |  | P2 weekly drafting | has | LIMITS |  |
| UCS |  | P2 weekly drafting | has | UCS |  |
| PLAN |  | P2 weekly drafting | has | PLAN |  |
| VIEW | V | P2 weekly drafting | has | VIEW |  |
| SELECTSIMILAR |  | P2 weekly drafting | has | SELECTSIMILAR |  |
| QSELECT |  | P2 weekly drafting | has | QSELECT |  |
| FILTER | FI | P2 weekly drafting | has | FILTER |  |
| ADDSELECTED |  | P2 weekly drafting | has | ADDSELECTED |  |
| HIDEOBJECTS |  | P2 weekly drafting | has | HIDEOBJECTS |  |
| ISOLATEOBJECTS | ISOLATE | P2 weekly drafting | has | ISOLATEOBJECTS |  |
| UNISOLATEOBJECTS | UNISOLATE | P2 weekly drafting | has | UNISOLATEOBJECTS |  |
| COPYBASE | Ctrl+Shift+C | P2 weekly drafting | has | COPYBASE |  |
| PASTEBLOCK | Ctrl+Shift+V | P2 weekly drafting | has | PASTEBLOCK |  |
| PASTEORIG |  | P2 weekly drafting | has | PASTEORIG |  |
| CHPROP |  | P2 weekly drafting | has | CHPROP |  |
| SETBYLAYER |  | P2 weekly drafting | has | SETBYLAYER |  |
| OPTIONS | OP | P2 weekly drafting | has | OPTIONS |  |
| CLEANSCREENON | Ctrl+0 | P2 weekly drafting | has | CLEANSCREENON |  |
| QUICKCALC | QC, Ctrl+8 | P2 weekly drafting | has | CAL |  |
| MEASUREGEOM | MEA | P2 weekly drafting | has | MEASUREGEOM |  |
| EXPORTPDF | EPDF | P2 weekly drafting | has | EXPORTPDF |  |
| ADCENTER | ADC, Ctrl+2 | P3 later | has | ADCENTER |  |
| TOOLPALETTES | TP, Ctrl+3 | P3 later | has | TOOLPALETTES |  |
| SHEETSET | SSM, Ctrl+4 | P3 later | has | SHEETSET | own .aksheets files; .dst files of other programs are not read |
| PUBLISH |  | P3 later | has | PUBLISH |  |
| FIELD |  | P3 later | has | FIELD | other programs see the last result as ordinary text |
| DATAEXTRACTION | DX | P3 later | has | DATAEXTRACTION |  |
| GEOMCONSTRAINT | GCON | P3 later | has | GEOMCONSTRAINT | all but Smooth; other programs see only the geometry |
| DIMCONSTRAINT | DCON | P3 later | has | DIMCONSTRAINT | other programs see only the geometry |
| PARAMETERS | PAR | P3 later | has | PARAMETERS |  |
| ACTRECORD |  | P3 later | has | ACTRECORD |  |
| SCRIPT | SCR | P3 later | has | SCRIPT |  |
| APPLOAD | AP | P3 later | has | APPLOAD | AutoLISP as text (.lsp) and scripts; compiled files, DCL dialog boxes and most vla- functions do not run |
| COMPARE |  | P3 later | has | COMPARE |  |
| TOLERANCE | TOL | P3 later | has | TOLERANCE |  |
| VIEWPORTS |  | P3 later | has | VIEWPORTS |  |
| VPCLIP |  | P3 later | has | VPCLIP |  |
| PDFIMPORT |  | P3 later | has | PDFIMPORT |  |
| PDFATTACH |  | P3 later | has | PDFATTACH |  |
| IMAGECLIP | ICL | P3 later | has | XCLIP |  |
| SPELL | SP | P3 later | has | SPELL |  |
| TXTEXP |  | P3 later | has | TXTEXP |  |
| TEXTMASK |  | P3 later | has | TEXTMASK |  |
| TEXTFIT |  | P3 later | has | TEXTFIT |  |
| ARCTEXT |  | P3 later | has | ARCTEXT |  |
| BURST |  | P3 later | has | BURST |  |
| NCOPY |  | P3 later | has | NCOPY |  |
| BCOUNT |  | P3 later | has | BCOUNT |  |
| EXTRIM |  | P3 later | has | EXTRIM |  |
| MOCORO |  | P3 later | has | MOCORO |  |
| SUPERHATCH |  | P3 later | has | SUPERHATCH |  |
| BREAKLINE |  | P3 later | has | BREAKLINE |  |
| FLATTEN |  | P3 later | has | FLATTEN |  |
| MSTRETCH |  | P3 later | has | MSTRETCH |  |
| XPLODE |  | P3 later | has | XPLODE |  |
| TCOUNT |  | P3 later | has | TCOUNT |  |
| FASTSEL |  | P3 later | has | FASTSEL |  |
| CLOSELINE |  | P3 later | has | CLOSELINE |  |
| RAPIDDIST |  | P3 later | has | RAPIDDIST |  |
| CHANGEBASE |  | P3 later | has | CHANGEBASE |  |
| AUTOLAYER |  | P3 later | has | AUTOLAYER |  |
| AREATABLE |  | P3 later | has | AREATABLE |  |
| ALIASEDIT |  | P3 later | has | ALIASEDIT |  |
| SYSVDLG |  | P3 later | has | SYSVDLG |  |
| SETVAR | SET | P3 later | has | SETVAR |  |
| BCLOSE | BC | P3 later | has | REFCLOSE |  |
| BSAVE | BS | P3 later | has | BSAVE |  |
