# Nesting flat parts on sheets

`NEST` lays selected parts out on sheets with as little waste as it can. It is a command on the
drafting side.

1. Draw or open the parts (DXF or DWG). A part is a closed outline: a polyline, spline, circle,
   or lines and arcs that meet end to end. Closed outlines inside it are holes. Text, score lines
   and marks inside it travel with it.
2. Type `NEST`, select everything, press Enter.
3. Press Enter to nest, or change a setting first:
   - **Sheet**: length,width (`2440,1220`, or `8',4'`). Length 0 means a roll.
   - **Gap**: least distance between parts, cut width included. **Edge**: clear border.
   - **Turn**: `Free`, `None`, or a step such as `90` or `180` where there is a grain.
   - **Flip**: parts may be turned face down.
   - **Copies** of every part. A text `x4`, `QTY 4` or `4 NOS` on a part sets its own count.
   - **Time** in seconds. Longer packs tighter. Large jobs need more.
   - **Names**: writes each part's name on each piece, on layer `NEST-NAMES`.
   - **Holes**: small parts may go inside the holes of large ones.

The sheets are drawn beside the originals, with the share of each sheet that is used. Each piece is
one group, so its holes and marks move with it. After moving pieces by hand, `NESTCHECK` selects
those that overlap, sit closer than the gap or leave the sheet. To send sheets to the cutter,
`WBLOCK` them to a DXF and switch off layer `NEST-SHEET`.

The screen does not respond while `NEST` runs, and Esc does not stop it.

## How it works, and how well

The method is sparrow's (J. Gardeyn and T. Wauters, "An open-source heuristic to reboot 2D
nesting research", 2025), written again here in C++ with fixed sheets, holes and several
threads: parts are placed greedily, then pushed into less room and the overlaps worked out.
That is what a roll and jobs of up to 40 pieces use (small sheet jobs also try the way below).

Larger jobs on sheets are laid by matching edges. Each free part's outline is held against the open
edges on the sheet, chord to chord, and every place is judged on a picture of distances: a part
scores for the share of its outline that has a neighbour close by. The best of all parts goes on, so
strips of like shape stack side by side at exact angles. For the rest of the time every core takes
2 to 10 neighbours off a sheet and lays the spot again with them and the parts still waiting, keeping
what holds more. Many parts wait at first; fewer and fewer towards the end. Every place is confirmed
with exact geometry.

Other ways looked at: no-fit polygon packers such as SVGnest and Deepnest (weaker, discrete
angles), and the commercial Solid Edge 2D Nesting and NestFab.

Density on the usual strip-packing sets (higher is better), 60 s on 4 cloud cores, against
sparrow's published average over 20-minute runs:

| Set | NEST | sparrow, 20 min |
|---|---|---|
| jakobs1 | 89.0 | 89.1 |
| albano | 87.7 (89.2 at 4 min) | 89.5 |
| dagli | 86.9 | 89.2 |
| marques | 89.1 | 90.9 |
| swim | 74.3 | 78.3 |

`tools/nest_bench` repeats these.

A real job of 792 hair strips on 3000 x 1500 sheets (gap 5, edge 10, any angle, no flip) takes 16
sheets and 102 mm of a 17th in 8 minutes on 4 cores. The way small jobs are laid took 22, and
NestFab took 15 in about 35 minutes. Results vary from run to run by a fraction of a sheet.
