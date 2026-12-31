# Nesting flat parts on sheets

`NEST` lays selected parts out on sheets with as little waste as it can. It is a command on the
drafting side.

`NEST` opens the **Nesting screen** (also the Nest button on the Home ribbon). Its tabs run in the
order of the work: **Parts**, **Sheets**, **Nesting**, **Export**, with **File** to keep a job (`.snest`).

- **Parts**: bring them in from the drawing, DXF or DWG, a CSV table, or plain shapes. In the
  importer each layer is marked **Cut** (outlines and holes), **Attach** (etching and names, which
  travel with their part) or **Ignore**. The detailed grid sets each part's allowed rotation (0, 180,
  90 or Any), tilt, mirror and priority.
  **Split Bent** cuts strongly bent strips in two so that they nest tighter (below); **Join Again** puts them back.
- **Sheets**: any number of sizes, each with a quantity.
- **Nesting**: part spacing, edge spacing, mode (below), direction, run time; Start and Stop. Each better layout is
  listed as it is found.
- **Export**: put the nest into the drawing, export DXF or DWG (cut and attach layers kept), summary
  and detailed reports, CSV.

The typed command is `-NEST`; in a session without the screen (scripts, the AI link from outside
the app) it is still `NEST`. It works like this:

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
   - **Mode**: the way of nesting, as below.

The sheets are drawn beside the originals, with the share of each sheet that is used. Each piece is
one group, so its holes and marks move with it. After moving pieces by hand, `NESTCHECK` selects
those that overlap, sit closer than the gap or leave the sheet. To send sheets to the cutter,
`WBLOCK` them to a DXF and switch off layer `NEST-SHEET`.

The app does not respond while the typed command runs, and Esc does not stop it. The Nesting screen
runs in the background and has a Stop button.

## Modes

| Mode | For | Needs |
|---|---|---|
| Ribbons | long curved strips, such as hair locks and organic profiles | one sheet size, any rotation, no flipping |
| Surfaces | large sheets with curved edges, such as developed surfaces | the same |
| General | everything else: brackets, grain directions, rolls, several sheet sizes, small parts in holes | |
| Automatic | picks one of the three by the shapes and the time given | |

A job that Ribbons or Surfaces cannot take is nested the General way, whichever is chosen.

## Splitting strongly bent strips

Nothing else gets into a tight bend, so a few hooked strips cost a lot of sheet. **Parts > Split Bent** cuts the ones in
two where it saves most, up to the number of pieces you give:

- The joint is a right-angled arrow with its tip on the middle line, and a notch of the same shape. There is no gap
  between them: allow for the weld as for any other joint.
- `A5` becomes `A5a` and `A5b`, on the metal too. A name that ends in a letter already, `A5a`, becomes `A5a1` and
  `A5a2`, so no other part changes its name.
- Each piece runs at least 400 mm along its middle, or what you set. Strips wider than 60 mm, or what you set, stay
  whole, and so do parts with holes, plates, and frame parts with slots for others.
- Each cut is a weld more. Every place across a strip is looked at, and what counts is how much pocket (where a disc of
  120 mm radius does not get in) the cut opens. A strip that would give less than 20 cm² is left alone.

Whether a cut is allowed where it lies, for strength or looks, the program does not know: look through the list first.
Measured on two real jobs of 800 to 860 ribbons, 2 minutes on 4 cores: 100 cuts took about half a sheet of 14.

## How it works, and how well

### Ribbons and Surfaces

This search is our own (`core/src/nesting_curves.cpp`). It begins from a whole layout of the General way,
made in a tenth of the time. Then:

- Every part has a picture of distances to its outline, and every sheet one of distances to what lies on
  it. Laying the one on the other shows how deep a part would sink into the others at any place, so all
  places at 80 to 160 angles are looked through in a few milliseconds, and the best ones settled exactly.
- More than a sheet's worth of parts is kept waiting. One sheet at a time, a few neighbours are taken off
  and the room filled again from all that waits. A part counts for its area and part of the hollow beside
  it, so awkward parts go on early, and the easy ones are left for the end.
- A part may also be pressed in where it nearly fits: all others move and turn a little until everything
  is clear (springs, solved together), and one that is in the way goes back to wait.
- Between moves the parts are drawn together, which gathers the loose room into one gap a part can use.
- In the second half all parts are put back, and the last sheet is made shorter step by step.

On few sheets every core searches by itself, and the best goes on in several rounds.

### General


The method for rolls and small jobs is sparrow's (J. Gardeyn and T. Wauters, "An open-source heuristic to reboot 2D
nesting research", 2025), written again here in C++ with fixed sheets, holes and several
threads: parts are placed greedily, then pushed into less room and the overlaps worked out.
A roll and jobs of up to 40 pieces use it (small sheet jobs also try the way below).

Larger jobs on sheets are laid by matching edges. Each free part's outline is held against the open
edges on the sheet, chord to chord, and every place is judged on a picture of distances: a part
scores for the share of its outline that has a neighbour close by. The best of all parts goes on, so
strips of like shape stack side by side at exact angles.

For the rest of the time every core improves one sheet at a time. It takes a few neighbours off, or
nothing, and either lays the spot again or presses in a part that still waits: the part goes where it
nearly fits, and everything on the sheet moves and turns a little until all are clear again. That
gathers the loose room between many parts, which no single part could use. Now and then a part also
makes way for a larger one much like it. With more cores than sheets, several work on one sheet and the
first to better it wins. When all that waits fits one sheet, and the sheets are full enough that one
could still be saved, the emptiest sheet is broken up to try for one fewer. When none can be saved, the
next sheet is opened in good time, so that it is improved like the others. When sheets are short, parts
that keep going without slowly count for more. At the end the parts of the last sheet are laid anew on
narrower and narrower ones, which leaves the largest offcut. Every place is confirmed with exact geometry. Parts with set angles are only moved, not turned, and only parts that may be
flipped are.

With several sheet sizes (`Options::stock`) the mix of least area is looked for, or of least cost
where costs are given. Each size in turn is the main one of a first layout, and the best goes on. What
waits is then closed with the cheapest one to three sheets that take it, and now and then the search
goes back to the best layout with other sheets broken up. On small jobs the parts of a sheet, or of the
two emptiest, are also pressed onto a cheaper sheet. A size may have a limited number of sheets. When
they run out, the parts of the lowest priority are left out, and a part that only few sheets take has
those before parts that go anywhere. While there is enough for all, priority changes nothing.

While it runs, `Options::better` is given every better whole layout, beginning at once with plain rows.
Told to stop, it returns the best so far; before the first real layout is ready, the parts without a
place yet lie in plain rows.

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

`tools/nest_bench/bench.cpp` repeats these. `tools/nest_bench/jobs.cpp` makes up jobs of many sheets. The
mean of three or four runs on 4 cloud cores, in sheets, the last one counted by its length used:

| Job | Before | Now |
|---|---|---|
| 250 curved strips, 25 s | 4.83 | 4.60 |
| 200 brackets, some with holes | 6.80 (12 s) | 6.55 (10 s) |
| 792 curved strips, 8 min (one run each) | 14.00 | 13.29 |

sparrow, 100 s, one run each, on one roll as high as the sheets: 4.97 and 6.60 sheets' length for the first two.

Before these last changes a real job of 792 hair strips on 3000 x 1500 sheets (gap 5, edge 10, any angle, no flip) took 16
sheets, the last filled to about 2300 mm, in 2 1/2 to 8 minutes on 4 cores (17 sheets in 40 s). NestFab took 15,
the last filled to 1670 mm, in about 35 minutes. Results vary from run to run by a fraction of a
sheet, and longer runs still gain.
