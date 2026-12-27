#include "icons.hpp"
#include "../icon_draw.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace ak::app {
namespace {
// A 24 by 24 sheet, y down. Letters: l open line, z closed line, f filled shape, c circle x y r,
// a arc x y r from to (degrees, clockwise from the right), d dot x y r, r box x0 y0 x1 y1,
// b filled box, q curve (4 points). '!' switches to the accent, '.' back, '-' dashed on, '=' dashed off.
struct Def { const char* name; const char* s; };
const Def kIcons[] = {
    {"LINE", "l 4 20 20 4 ! d 4 20 2 d 20 4 2"},
    {"PLINE", "l 3 19 9 8 a 13 8 4 180 360 l 17 8 21 19 ! d 3 19 1.8 d 9 8 1.8 d 17 8 1.8 d 21 19 1.8"},
    {"CIRCLE", "c 12 12 8.5 ! d 12 12 1.8 l 12 12 18 6"},
    {"ARC", "a 12 17 10 190 350 ! d 2.2 15 1.8 d 12 7 1.8 d 21.8 15 1.8"},
    {"RECTANG", "r 3 6 21 18 ! d 3 18 1.8 d 21 6 1.8"},
    {"POLYGON", "z 12 3 20.5 9.2 17.3 19.2 6.7 19.2 3.5 9.2 ! d 12 12 1.8"},
    {"ELLIPSE", "e 12 12 9.5 5.5 ! d 12 12 1.8"},
    {"SPLINE", "q 3 18 8 0 15 24 21 6 ! d 3 18 1.8 d 21 6 1.8"},
    {"POINT", "l 12 5 12 19 l 5 12 19 12 ! d 12 12 2.4"},
    {"XLINE", "- l 2 20 22 4 = ! d 9 14.4 1.8 d 15 9.6 1.8"},
    {"RAY", "l 5 19 22 5 ! d 5 19 2"},
    {"DONUT", "! c 12 12 6.6 c 12 12 7.4 c 12 12 8.2 . c 12 12 9 c 12 12 5.8"},
    {"REVCLOUD", "a 7 9 4 130 300 a 14 7 4 190 350 a 19 12 3.4 260 80 a 14 17 4 0 160 a 6.5 15.5 3.6 50 250"},
    {"SOLID", "! f 4 19 9 5 20 8 17 19"},
    {"WIPEOUT", "l 3 5 21 5 l 3 10 21 10 l 3 15 21 15 l 3 20 21 20 ! z 7 7 17 7 17 17 7 17"},
    {"HATCH", "r 3 5 21 19 ! l 3 12 10 5 l 3 19 17 5 l 10 19 21 8 l 17 19 21 15"},
    {"GRADIENT", "r 3 5 21 19 ! b 4 6 7 18 l 9 6 9 18 l 11 6 11 18 l 14 6 14 18 l 18 6 18 18"},
    {"REGION", "a 9 12 6 90 270 l 9 6 15 6 a 15 12 6 270 90 l 15 18 9 18 ! l 6 9 18 9 l 5 12 19 12 l 6 15 18 15"},
    {"MLINE", "l 3 16 9 7 21 7 ! l 7 19 12 12 21 12"},
    {"UNION", "! f 3 3 15 3 15 9 21 9 21 21 9 21 9 15 3 15 . z 3 3 15 3 15 9 21 9 21 21 9 21 9 15 3 15"},
    {"SUBTRACT", "! f 3 3 15 3 15 9 9 9 9 15 3 15 . z 3 3 15 3 15 9 9 9 9 15 3 15 - r 9 9 21 21"},
    {"INTERSECT", "! b 9 9 15 15 . r 3 3 15 15 r 9 9 21 21"},
    {"PDF", "l 5 2 15 2 20 7 20 22 5 22 5 2 l 15 2 15 7 20 7 ! l 8 18 8 11 a 8 13 2 270 450 l 12 18 12 11 l 16 18 16 11 19 11 l 16 14 18 14"},
    {"PDFOBJ", "l 3 2 11 2 15 6 15 12 l 3 2 3 18 9 18 l 11 2 11 6 15 6 ! l 12 15 19 15 l 16 12 19 15 16 18 l 12 21 21 21"},
    {"XATTACH", "r 3 3 15 18 l 6 7 12 7 l 6 11 12 11 ! l 17 21 17 12 a 19 12 2 180 360 l 21 12 21 19 a 18 19 3 0 90"},
    {"XREF", "r 3 4 21 20 l 3 8.5 21 8.5 ! d 6.5 12 1.4 l 10 12 18 12 d 6.5 16 1.4 l 10 16 18 16"},
    {"IMAGE", "r 3 5 21 19 ! d 8 9.5 1.8 l 4 17 9 13 12 15 16 10 20 15"},
    {"XCLIP", "- r 3 3 21 21 = ! r 7 7 17 17 l 7 12 12 17 l 12 7 17 12"},
    {"DIMBREAK", "l 4 6 4 20 l 20 6 20 20 l 4 12 9 12 l 15 12 20 12 ! l 12 5 12 21"},
    {"DIMJOGGED", "a 6 22 17 270 350 ! l 5 18 10 14 11 17 17 11 . d 17.5 10.5 1.8"},
    {"VIEW", "q 2 12 7 4 17 4 22 12 q 2 12 7 20 17 20 22 12 ! c 12 12 3.2 d 12 12 1.4"},
    {"UCS", "l 5 19 5 4 l 5 19 20 19 ! l 2.5 7 5 4 7.5 7 l 17 16.5 20 19 17 21.5 . r 3 17 7 21"},
    {"ARCTEXT", "a 12 22 13 210 330 ! l 4 11 6 5 9 10 l 5 9 8 8 l 15 10 18 5 20 11 l 16 8 19.5 9"},
    {"TEXTFIT", "l 4 5 4 19 l 20 5 20 19 ! l 9 16 12 7 15 16 l 10 13 14 13 l 6 20.5 18 20.5"},
    {"TEXTMASK", "l 2 6 22 6 l 2 12 22 12 l 2 18 22 18 ! z 7 4 17 4 17 20 7 20 l 9 16 12 8 15 16 l 10 13.5 14 13.5"},
    {"TXTEXP", "l 5 20 12 4 19 20 l 8 14 16 14 ! d 5 20 1.8 d 12 4 1.8 d 19 20 1.8 d 8 14 1.8 d 16 14 1.8"},
    {"EXTRIM", "c 12 12 6 ! l 1 12 6 12 l 18 12 23 12 l 12 1 12 6 l 12 18 12 23 . - l 7 12 17 12 ="},
    {"MOCORO", "l 12 3 12 21 l 3 12 21 12 ! a 12 12 7 -70 170 l 11 2.6 14.5 5.5 11 8"},
    {"XPLODE", "r 8 8 16 16 ! l 7 7 3 3 l 17 7 21 3 l 7 17 3 21 l 17 17 21 21"},
    {"CLOSELINE", "l 3 6 14 6 l 3 18 14 18 ! a 14 12 6 270 450 d 14 6 1.6 d 14 18 1.6"},
    {"SUPERHATCH", "r 3 4 21 20 ! c 7.5 8.5 2 c 13.5 8.5 2 c 7.5 14.5 2 c 13.5 14.5 2 a 19.5 8.5 2 110 250 a 19.5 14.5 2 110 250"},
    {"RAPIDDIST", "l 3 3 3 21 l 21 3 21 21 ! l 4 12 20 12 l 7 9.5 4 12 7 14.5 l 17 9.5 20 12 17 14.5 d 12 12 1.8"},
    {"AREATABLE", "z 3 10 8 3 14 6 12 12 ! r 9 13 21 21 l 9 17 21 17 l 14 13 14 21"},
    {"AUTOLAYER", "l 3 12 12 7 21 12 12 17 3 12 l 3 16.5 12 21.5 21 16.5 ! l 13 1.5 10 6 14 6 11 10"},
    {"TOLERANCE", "r 2 7 22 17 l 9 7 9 17 l 16 7 16 17 ! c 5.5 12 2 l 3 12 8 12 l 5.5 9.5 5.5 14.5 l 11 14.5 12.5 9.5 14 14.5 l 18 14.5 18 9.5"},
    {"RECORD", "c 12 12 9 ! f 12 7.5 15.2 8.8 16.5 12 15.2 15.2 12 16.5 8.8 15.2 7.5 12 8.8 8.8"},
    {"STOP", "c 12 12 9 ! b 8.5 8.5 15.5 15.5"},
    {"COMPARE", "r 2 4 13 16 ! r 11 8 22 20 l 14 12 19 12 l 14 16 19 16"},
    {"ADCENTER", "r 3 3 21 21 l 10 3 10 21 l 5 7 8 7 l 5 11 8 11 l 5 15 8 15 ! r 12.5 6 18.5 11 r 12.5 13.5 18.5 18.5"},
    {"PALETTES", "r 6 3 19 21 l 6 8 19 8 ! r 8.5 10.5 12 14 r 13.5 10.5 17 14 r 8.5 15.5 12 19 r 13.5 15.5 17 19"},
    {"AUDIT", "r 4 3 17 21 l 7 8 14 8 l 7 12 11 12 ! l 11 17 14 20 21 11"},
    {"FILTER", "z 3 4 21 4 14 12 14 20 10 17 10 12 ! l 6 7 18 7"},
    {"BOUNDARY", "l 2 6 22 6 l 2 18 22 18 l 6 2 6 22 l 18 2 18 22 ! z 7.5 7.5 16.5 7.5 16.5 16.5 7.5 16.5"},
    {"NEST", "r 2 5 22 19 ! l 5 8 11 8 11 12 8 12 8 16 5 16 5 8 l 13 8 19 8 19 16 10 16 10 14 13 14 13 8"},
    {"DIVIDE", "l 2 12 22 12 ! l 7 8 7 16 l 12 8 12 16 l 17 8 17 16"},
    {"MEASURE", "l 2 12 22 12 ! d 6 12 1.8 d 11 12 1.8 d 16 12 1.8"},
    {"ERASE", "l 4 20 20 20 ! z 8 16 4 12 13 4 19 10 13 16 l 8.5 8 14.5 14"},
    {"MOVE", "l 12 3 12 21 l 3 12 21 12 l 9.5 5.5 12 3 14.5 5.5 l 9.5 18.5 12 21 14.5 18.5 l 5.5 9.5 3 12 5.5 14.5 l 18.5 9.5 21 12 18.5 14.5"},
    {"COPY", "r 3 3 14 14 ! r 9 9 21 21"},
    {"MIRROR", "- l 12 2 12 22 = z 9 6 9 18 2 18 ! z 15 6 15 18 22 18"},
    {"ROTATE", "a 12 13 8 -60 200 ! l 12.5 2.5 16 6 12 9.5 d 12 13 1.8"},
    {"SCALE", "r 3 12 12 21 ! - r 3 3 21 21 = l 13 11 18 6 l 14.5 6 18 6 18 9.5"},
    {"STRETCH", "l 3 7 12 7 l 3 17 12 17 l 3 7 3 17 ! l 12 7 21 7 21 17 12 17 l 13 12 18 12 l 16 10 18 12 16 14"},
    {"OFFSET", "a 20 20 9 180 270 ! a 20 20 15 180 270"},
    {"TRIM", "l 12 2 12 22 l 2 12 10 12 ! - l 14 12 22 12 ="},
    {"EXTEND", "l 20 2 20 22 l 2 12 10 12 ! l 10 12 18 12 l 15 9 18 12 15 15"},
    {"FILLET", "l 3 20 3 13 l 13 3 21 3 ! a 13 13 10 180 270"},
    {"CHAMFER", "l 3 21 3 12 l 12 3 21 3 ! l 3 12 12 3"},
    {"BREAK", "l 2 12 8 12 l 16 12 22 12 ! d 8 12 1.8 d 16 12 1.8"},
    {"BREAKATPOINT", "l 2 12 11 12 l 13 12 22 12 ! l 12 6 12 18"},
    {"JOIN", "l 2 16 9 12 l 22 16 15 12 ! l 9 12 15 12 d 9 12 1.8 d 15 12 1.8"},
    {"EXPLODE", "r 8 8 16 16 ! l 6 6 3 3 l 18 6 21 3 l 6 18 3 21 l 18 18 21 21"},
    {"LENGTHEN", "l 2 15 14 15 ! - l 14 15 22 15 = l 4 8 20 8 l 17 5.5 20 8 17 10.5"},
    {"PEDIT", "l 3 18 8 8 14 14 ! l 14 14 20 5 z 17 3.5 21.5 5.5 20 8.5"},
    {"ARRAY", "b 3 3 8 8 ! r 10 3 15 8 r 17 3 22 8 r 3 10 8 15 r 10 10 15 15 r 17 10 22 15 r 3 17 8 22 r 10 17 15 22 r 17 17 22 22"},
    {"ARRAYPOLAR", "d 12 12 1.8 b 10 2 14 6 ! r 17 5 21 9 r 18 13 22 17 r 10 18 14 22 r 2 13 6 17 r 3 5 7 9"},
    {"ALIGN", "z 3 10 9 4 13 8 7 14 ! l 4 20 21 20 z 12 13 20 13 20 18 12 18"},
    {"REVERSE", "l 3 8 21 8 l 17 4 21 8 17 12 ! l 21 16 3 16 l 7 12 3 16 7 20"},
    {"MATCHPROP", "! z 13 3 21 11 17 14 10 7 . l 12 10 4 18 6 20 14 12"},
    {"DRAWORDER", "f 3 3 14 3 14 14 3 14 ! r 9 9 21 21"},
    {"OVERKILL", "l 3 8 21 8 l 3 11 21 11 ! l 8 14 16 21 l 16 14 8 21"},
    {"TEXT", "l 5 20 12 4 19 20 l 7.6 14 16.4 14"},
    {"MTEXT", "l 3 15 8 4 13 15 l 4.8 11 11.2 11 ! l 15 6 21 6 l 15 10 21 10 l 15 14 21 14 l 3 19 21 19"},
    {"TEXTEDIT", "l 3 18 8 6 13 18 l 5 14 11 14 ! l 14 19 21 8 z 21 8 19 6.8 13.4 15.4 13 19"},
    {"GChorizontal", "l 3 12 21 12 ! l 6 7 6 17 l 18 7 18 17"},
    {"GCvertical", "l 12 3 12 21 ! l 7 6 17 6 l 7 18 17 18"},
    {"GCparallel", "l 4 19 12 5 ! l 12 19 20 5"},
    {"GCperpendicular", "l 4 19 20 19 ! l 12 19 12 4"},
    {"GCcollinear", "l 3 17 10 13 ! l 14 11 21 7"},
    {"GCcoincident", "l 4 20 12 12 l 12 12 20 18 ! d 12 12 3.4"},
    {"GCconcentric", "c 12 12 9 ! c 12 12 4"},
    {"GCtangent", "c 12 14 7 ! l 3 7 21 7"},
    {"GCequal", "! l 5 9 19 9 l 5 15 19 15"},
    {"GCsymmetric", "l 4 6 9 12 4 18 l 20 6 15 12 20 18 ! l 12 3 12 21"},
    {"GCfix", "r 6 11 18 20 ! a 12 11 4.5 180 360"},
    {"AUTOCONSTRAIN", "r 4 8 16 20 ! l 18 3 18 9 l 15 6 21 6"},
    {"PARAMETERS", "l 4 7 10 7 l 4 12 10 12 l 4 17 10 17 ! l 14 7 20 7 l 14 12 20 12 l 14 17 20 17"},
    {"FIELD", "l 3 6 9 6 l 6 6 6 18 ! l 12 4 21 4 21 20 12 20 z l 14 9 19 9 l 14 13 19 13"},
    {"SPELL", "l 3 14 7 4 11 14 l 4.6 10 9.4 10 ! l 9 17 13 21 21 9"},
    {"DIM", "l 3 4 3 20 l 21 4 21 20 ! l 4 9 20 9 l 7 6.5 4 9 7 11.5 l 17 6.5 20 9 17 11.5"},
    {"DIMLINEAR", "l 3 4 3 20 l 21 4 21 20 ! l 4 9 20 9 l 7 6.5 4 9 7 11.5 l 17 6.5 20 9 17 11.5"},
    {"DIMROTATED", "l 3 18 9 21 l 14 3 21 7 ! l 5 19 17 5 l 5 15.5 5 19 8.5 18 l 13.5 6 17 5 17 8.5"},
    {"HATCHEDIT", "l 3 4 14 4 l 3 4 3 20 14 20 ! l 3 12 11 4 l 3 20 13 10 l 13 19 20 12 22 14 15 21 13 21 13 19"},
    {"DIMALIGNED", "l 3 14 8 21 l 15 3 21 11 ! l 5 16 17 6"},
    {"DIMRADIUS", "a 12 12 9 0 360 ! l 12 12 18.4 5.6 d 12 12 1.6 l 14.5 6.5 18.4 5.6 17.5 9.5"},
    {"DIMDIAMETER", "a 12 12 9 0 360 ! l 5.6 18.4 18.4 5.6"},
    {"DIMANGULAR", "l 20 20 4 20 15 4 ! a 4 20 12 -58 0"},
    {"DIMARC", "a 12 20 9 200 340 ! a 12 20 14 200 340"},
    {"DIMORDINATE", "c 6 16 3 ! l 6 16 14 16 18 8 22 8"},
    {"DIMBASELINE", "l 3 4 3 20 ! l 3 9 13 9 13 6 l 3 16 21 16 21 6"},
    {"DIMCONTINUE", "l 3 5 3 19 l 12 5 12 19 l 21 5 21 19 ! l 3 12 21 12"},
    {"DIMCENTER", "c 12 12 8 ! l 12 8 12 16 l 8 12 16 12"},
    {"QDIM", "l 3 13 3 21 l 9 13 9 21 l 15 13 15 21 l 21 13 21 21 ! l 3 9 21 9 f 13 1 8 7 11.5 7 10 11 15.5 5 12 5"},
    {"MLEADER", "l 4 20 11 9 21 9 ! f 4 20 4.8 15.2 8 17.2 . l 14 5 20 5"},
    {"CENTERLINE", "l 3 5 21 5 l 3 19 21 19 ! - l 2 12 22 12 ="},
    {"TABLE", "r 3 4 21 20 l 3 9 21 9 l 9 4 9 20 l 15 4 15 20 l 3 14.5 21 14.5"},
    {"LAYER", "z 12 3 22 8 12 13 2 8 ! l 2 12 12 17 22 12 l 2 16 12 21 22 16"},
    {"LAYOFF", "a 12 10 6 140 400 l 9 18 15 18 l 10 21 14 21 ! l 4 3 20 21"},
    {"LAYON", "a 12 10 6 140 400 l 9 18 15 18 l 10 21 14 21 ! l 12 1 12 3 l 3 4 5 5 l 21 4 19 5"},
    {"LAYISO", "z 12 3 22 8 12 13 2 8 ! f 12 12 19 16 12 20 5 16"},
    {"LAYFRZ", "l 12 3 12 21 l 4 7.5 20 16.5 l 20 7.5 4 16.5 ! l 9.5 4 12 6.5 14.5 4 l 9.5 20 12 17.5 14.5 20"},
    {"LAYTHW", "c 12 12 4 ! l 12 2 12 5 l 12 19 12 22 l 2 12 5 12 l 19 12 22 12 l 5 5 7 7 l 17 17 19 19 l 19 5 17 7 l 5 19 7 17"},
    {"LAYLCK", "r 5 11 19 21 ! a 12 11 4.5 180 360"},
    {"LAYULK", "r 5 11 19 21 ! a 12 9 4.5 180 330"},
    {"LAYMCUR", "z 12 9 21 13.5 12 18 3 13.5 ! l 12 2 12 10 l 9 7 12 10 15 7"},
    {"LAYMCH", "z 9 4 16 8 9 12 2 8 ! z 15 13 22 17 15 21 8 17"},
    {"BLOCK", "r 3 3 10 10 c 17 7 3.5 ! r 3 13 21 21"},
    {"INSERT", "r 3 10 14 21 ! l 21 3 13 11 l 13 5.5 13 11 18.5 11"},
    {"ATTDEF", "z 3 7 13 7 21 14 13 21 3 21 ! d 7 14 1.8 l 11 14 16 14"},
    {"REFEDIT", "r 3 3 15 15 ! l 12 21 20 9 z 20 9 18 7.8 12 17 12 21"},
    {"GROUP", "- r 2 2 22 22 = r 5 5 12 12 ! c 16 16 3.6"},
    {"UNGROUP", "r 3 3 10 10 ! c 17 17 4 l 13 4 20 4 l 4 13 4 20"},
    {"BURST", "r 9 9 15 15 l 12 2 12 6 l 12 18 12 22 l 2 12 6 12 l 18 12 22 12 ! l 5 5 7 7 l 19 5 17 7"},
    {"DIST", "l 3 17 17 3 21 7 7 21 3 17 ! l 6 14 8 16 l 9 11 12 14 l 12 8 14 10 l 15 5 18 8"},
    {"AREA", "z 4 19 7 5 20 8 18 20 ! l 7 16 11 9 l 11 17 16 9"},
    {"ID", "l 12 3 12 21 l 3 12 21 12 ! c 12 12 4"},
    {"LIST", "l 9 5 21 5 l 9 12 21 12 l 9 19 21 19 ! d 5 5 1.8 d 5 12 1.8 d 5 19 1.8"},
    {"PROPERTIES", "r 3 3 21 21 l 3 8 21 8 ! l 6 12 10 12 l 13 12 18 12 l 6 16 10 16 l 13 16 18 16"},
    {"FIND", "c 10 10 6 ! l 14.5 14.5 21 21"},
    {"QSELECT", "- r 3 3 15 15 = ! f 12 10 21 15 17 16.5 19 21 16.5 22 14.5 17.5 12 20"},
    {"SELECTALL", "- r 3 3 21 21 = ! r 7 7 17 17"},
    {"CUTCLIP", "c 6 18 3 c 18 18 3 ! l 8 15.6 17 3 l 16 15.6 7 3"},
    {"COPYCLIP", "z 5 3 13 3 16 6 16 16 5 16 ! l 8 19 8 21 20 21 20 9 18 9"},
    {"PASTECLIP", "r 4 4 18 21 b 8 2 14 6 ! r 10 10 21 22"},
    {"NEW", "z 5 3 14 3 19 8 19 21 5 21 l 14 3 14 8 19 8"},
    {"OPEN", "l 3 19 3 5 9 5 11 8 19 8 19 11 ! z 3 19 7 11 22 11 18 19"},
    {"SAVE", "z 3 3 18 3 21 6 21 21 3 21 ! r 7 13 17 21 . r 8 3 15 8"},
    {"SAVEAS", "z 3 3 16 3 19 6 19 11 l 3 3 3 19 10 19 r 7 3 13 7 ! l 12 21 20 12 z 20 12 18.5 10.8 12 18 12 21"},
    {"PLOT", "r 7 3 17 8 z 3 8 21 8 21 17 3 17 ! r 7 14 17 21"},
    {"UNDO", "! l 8 4 3 9 8 14 . l 3 9 15 9 a 15 14 5 -90 90 l 15 19 9 19"},
    {"REDO", "! l 16 4 21 9 16 14 . l 21 9 9 9 a 9 14 5 90 270 l 9 19 15 19"},
    {"ZOOMEXT", "c 10 10 6 l 14.5 14.5 21 21 ! l 7.5 9 7.5 7.5 9 7.5 l 12.5 11 12.5 12.5 11 12.5"},
    {"ZOOMWIN", "c 10 10 6 l 14.5 14.5 21 21 ! r 7.5 7.5 12.5 12.5"},
    {"ZOOMPREV", "c 10 10 6 l 14.5 14.5 21 21 ! l 10 7 7 10 10 13 l 7 10 13 10"},
    {"PAN", "l 8 21 5 14 4 11 7 11 9 14 9 5 l 9 11 9 4 11.5 4 11.5 11 l 11.5 4 14 4 14 11 l 14 5 16.5 5 16.5 12 l 16.5 7 19 7 19 15 17 21 8 21"},
    {"REGEN", "a 12 12 8 200 340 a 12 12 8 20 160 ! l 20 5 19.5 9.5 15 9 l 4 19 4.5 14.5 9 15"},
    {"VPORTS", "r 3 4 21 20 ! r 6 7 13 17 r 15 7 19 12"},
    {"APPLOAD", "l 14 2 5 2 5 22 19 22 19 7 14 2 14 7 19 7 ! l 10 11 8 14 10 17 l 14 11 16 14 14 17"},
    {"SHEETSET", "r 3 8 16 21 ! - l 6 8 6 5 19 5 19 18 16 18 l 9 5 9 2 22 2 22 15 19 15 = l 6 12 13 12 l 6 15 13 15"},
    {"LAYOUT", "r 3 4 21 20 ! - r 6 7 18 17 ="},
    {"STYLE", "l 4 19 10 4 16 19 l 6 14 14 14 ! l 15 21 22 12"},
    {"DIMSTYLE", "l 3 4 3 15 l 17 4 17 15 l 3 8 17 8 ! l 13 21 21 12"},
    {"LINETYPE", "l 3 6 21 6 ! - l 3 12 21 12 = . l 3 18 9 18 l 12 18 13 18 l 16 18 21 18"},
    {"COLOR", "f 3 3 11 3 11 11 3 11 ! f 13 3 21 3 21 11 13 11 f 3 13 11 13 11 21 3 21 . r 13 13 21 21"},
    {"PURGE", "l 5 7 6.5 21 17.5 21 19 7 l 3 7 21 7 l 9 7 9 4 15 4 15 7 ! l 10 11 10 17 l 14 11 14 17"},
    {"UNITS", "l 3 8 21 8 21 16 3 16 3 8 ! l 7 8 7 12 l 11 8 11 13 l 15 8 15 12 l 18 8 18 12"},
    {"OPTIONS", "c 12 12 4 ! l 12 2 12 5 l 12 19 12 22 l 2 12 5 12 l 19 12 22 12 . l 5 5 7 7 l 17 17 19 19 l 19 5 17 7 l 5 19 7 17"},
    {"HELP", "c 12 12 9 ! a 12 9.5 3 180 380 l 14.6 10.8 12 13 12 14.5 d 12 17.5 1.2"},
    {"CLOSE", "l 5 5 19 19 l 19 5 5 19"},
    // status bar
    {"SNAP", "d 5 5 1.3 d 12 5 1.3 d 19 5 1.3 d 5 12 1.3 d 19 12 1.3 d 5 19 1.3 d 12 19 1.3 d 19 19 1.3 ! c 12 12 3"},
    {"GRID", "l 3 8 21 8 l 3 16 21 16 l 8 3 8 21 l 16 3 16 21"},
    {"ORTHO", "l 5 3 5 19 21 19 ! l 5 14 10 14 10 19"},
    {"POLAR", "l 3 19 21 19 l 3 19 18 6 ! a 3 19 11 -41 0"},
    {"OSNAP", "r 5 5 19 19 ! d 5 5 2 d 19 5 2 d 5 19 2 d 19 19 2"},
    {"OTRACK", "r 9 9 15 15 ! - l 12 2 12 22 l 2 12 22 12 ="},
    {"DYN", "l 4 4 12 12 l 12 12 12 7 l 12 12 7 12 ! r 11 14 22 20"},
    {"LWT", "l 3 6 21 6 ! b 3 10 21 12.5 b 3 16 21 20.5"},
    {"QP", "r 3 5 21 19 ! l 6 9 11 9 l 6 12 15 12 l 6 15 13 15"},
    {"CLEAN", "l 3 9 3 3 9 3 l 15 3 21 3 21 9 l 21 15 21 21 15 21 l 9 21 3 21 3 15"},
    {"BULB", "a 12 10 6 140 400 l 9 18 15 18 l 10 21 14 21"},
    {"SUN", "c 12 12 4 l 12 2 12 5 l 12 19 12 22 l 2 12 5 12 l 19 12 22 12 l 5 5 7 7 l 17 17 19 19 l 19 5 17 7 l 5 19 7 17"},
    {"SNOW", "l 12 3 12 21 l 4 7.5 20 16.5 l 20 7.5 4 16.5"},
    {"LOCK", "r 5 11 19 21 a 12 11 4.5 180 360"},
    {"OPENLOCK", "r 5 11 19 21 a 12 9 4.5 180 330"},
    {"PRINTER", "r 7 3 17 8 z 3 8 21 8 21 17 3 17 r 7 14 17 21"},
    {"NOPRINTER", "r 7 3 17 8 z 3 8 21 8 21 17 3 17 ! l 3 3 21 21"},
};
const std::unordered_map<std::string, const char*>& table() {
  static const auto t = [] { std::unordered_map<std::string, const char*> m; for (auto& d : kIcons) m[d.name] = d.s; return m; }();
  return t;
}
}  // namespace

bool hasIcon(const char* n) { return table().count(n) > 0; }

const char* iconLetters(const char* name) {
  const auto it = table().find(name);
  return it == table().end() ? nullptr : it->second;
}

void drawIcon(ImDrawList* dl, const char* name, ImVec2 o, float size, ImU32 ink, ImU32 accent) {
  const char* old = iconLetters(name);
  if (!art::draw(dl, art::draftDrawing(name), old, o, size, ink) && old) drawIconText(dl, old, o, size, ink, accent);
}

void drawMark(ImDrawList* dl, const char* name, ImVec2 o, float size, ImU32 ink, ImU32 accent) {
  if (const char* s = iconLetters(name)) drawIconText(dl, s, o, size, ink, accent);
}

void drawIconText(ImDrawList* dl, const char* s, ImVec2 o, float size, ImU32 ink, ImU32 accent, ImU32 wash) {
  const float k = size / 24, th = size < 22 ? 1.3f : size / 24 * 1.5f;
  ImU32 col = ink;
  bool dash = false;
  auto P = [&](float x, float y) { return ImVec2(o.x + x * k, o.y + y * k); };
  auto path = [&](std::vector<ImVec2> p, bool closed) {
    if (closed && !p.empty()) p.push_back(p.front());
    if (!dash) { dl->AddPolyline(p.data(), int(p.size()), col, th); return; }
    for (std::size_t i = 0; i + 1 < p.size(); ++i) {
      float dx = p[i + 1].x - p[i].x, dy = p[i + 1].y - p[i].y, L = std::sqrt(dx * dx + dy * dy), st = 5 * k;
      for (float t = 0; t < L; t += st) { float e = std::min(t + st * 0.55f, L); dl->AddLine({p[i].x + dx * t / L, p[i].y + dy * t / L}, {p[i].x + dx * e / L, p[i].y + dy * e / L}, col, th); }
    }
  };
  while (*s) {
    char c = *s++;
    if (c == ' ') continue;
    if (c == '!') { col = accent; continue; }
    if (c == '.') { col = ink; continue; }
    if (c == '-') { dash = true; continue; }
    if (c == '=') { dash = false; continue; }
    std::vector<float> n;
    for (;;) {
      while (*s == ' ') ++s;
      // A minus sign that starts a number, not the dash switch.
      if (!(*s >= '0' && *s <= '9') && !(*s == '-' && s[1] >= '0' && s[1] <= '9')) break;
      char* e;
      n.push_back(std::strtof(s, &e));
      s = e;
    }
    std::vector<ImVec2> p;
    if (c == 'l' || c == 'z' || c == 'f') for (std::size_t i = 0; i + 1 < n.size(); i += 2) p.push_back(P(n[i], n[i + 1]));
    // Closed shapes are tinted, so that a surface or a solid reads as one at a glance.
    if (wash && !dash) {
      if (c == 'z' && p.size() > 2) dl->AddConcavePolyFilled(p.data(), int(p.size()), wash);
      else if (c == 'c' && n.size() > 2) dl->AddCircleFilled(P(n[0], n[1]), n[2] * k, wash);
      else if (c == 'e' && n.size() > 3) dl->AddEllipseFilled(P(n[0], n[1]), {n[2] * k, n[3] * k}, wash);
      else if (c == 'r' && n.size() > 3) dl->AddRectFilled(P(std::min(n[0], n[2]), std::min(n[1], n[3])), P(std::max(n[0], n[2]), std::max(n[1], n[3])), wash);
    }
    if (c == 'l') path(p, false);
    else if (c == 'z') path(p, true);
    else if (c == 'f') dl->AddConcavePolyFilled(p.data(), int(p.size()), col);
    else if (c == 'c' && n.size() > 2) dl->AddCircle(P(n[0], n[1]), n[2] * k, col, 0, th);
    else if (c == 'd' && n.size() > 2) dl->AddCircleFilled(P(n[0], n[1]), std::max(1.f, n[2] * k), col);
    else if (c == 'e' && n.size() > 3) dl->AddEllipse(P(n[0], n[1]), {n[2] * k, n[3] * k}, col, 0, 0, th);
    else if (c == 'r' && n.size() > 3) path({P(n[0], n[1]), P(n[2], n[1]), P(n[2], n[3]), P(n[0], n[3])}, true);
    else if (c == 'b' && n.size() > 3) dl->AddRectFilled(P(n[0], n[1]), P(n[2], n[3]), col);
    else if (c == 'a' && n.size() > 4) {
      float a0 = n[3], a1 = n[4];
      if (a1 < a0) a1 += 360;
      int m = std::max(4, int((a1 - a0) / 12));
      for (int i = 0; i <= m; ++i) { float a = (a0 + (a1 - a0) * float(i) / float(m)) * 3.14159265f / 180; p.push_back(P(n[0] + n[2] * std::cos(a), n[1] + n[2] * std::sin(a))); }
      path(p, false);
    } else if (c == 'q' && n.size() > 7) dl->AddBezierCubic(P(n[0], n[1]), P(n[2], n[3]), P(n[4], n[5]), P(n[6], n[7]), col, th);
  }
}

}  // namespace ak::app
