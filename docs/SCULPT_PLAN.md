# Sculpt mode: build plan

Aim: sculpting, remeshing and mesh tools in Shilpi that stand beside ZBrush and Blender for making
things, with Meshmixer's thickness, offset and capping. This page is enough to build from by itself.
Read `CLAUDE.md` first; its rules hold here (nothing GPL, own icons, no personal files, no release or
merge without the owner's yes).

## Working on it

- State: stages 1 to 5 and 7 are finished and on the branch; stage 6 is finished too. Stage 8 is done but for what is listed under it.
- Branch: `claude/sculpt-quality`, from `main` 8707d62. One builder at a time on this branch. Never push to
  `main`; the owner decides on the merge.
- Build and test (Ubuntu 24.04, packages in `.github/workflows/ci.yml`, job `linux-x64`):
  `cmake --preset linux-x64 && cmake --build --preset linux-x64 -j && ctest --preset linux-x64`
- The sculpt core (`core/src/sculpt/*.cpp` but `bridge.cpp`) needs no other library. For quick trials compile
  it alone: `g++ -std=c++20 -O2 -Icore/include -Icore/src/sculpt trial.cpp $(ls core/src/sculpt/*.cpp | grep -v bridge) -lpthread`.
- See the program without a screen: `Xvfb` with `AKRITI_GRAPHICS=vulkan`, `AKRITI_STARTUP_COMMANDS`,
  `AKRITI_SCREENSHOT_FRAMES` (docs/handover/CODEMAP.md).
- `tools/sculpt_bench` prints the figures each stage is judged by (how to build it is at its top). Run it before and
  after a change. `shapes.hpp` beside it makes the test shapes, also for `tests/test_sculpt.cpp`.
- One test outside this work, "nesting: more threads than sheets work together", fails by chance on a busy machine.
- Commit each stage by itself, with tests passing, and note under its heading here what was done and what was not.

## Rules for every feature

1. The work is a function in `core/src/sculpt/`, with no window code in it, declared in
   `core/include/akriti/sculpt/trimesh.hpp` (whole meshes) or `session.hpp` (what a brush or a panel does live).
2. It respects the mask and hidden faces, and keeps `mask`, `group`, `crease` and `mate` right.
3. One undo step in the session. Undo gives back exactly the numbers there were.
4. It can be typed: a line in `App::sculptIntercept` (`app/src/sculpt_app.cpp`), and in `sculpt_commands.cpp`
   when it makes sense on an unopened mesh. Then `tools/commands_md.py`, and a line in `docs/COMMANDS.md`.
5. A test in `tests/test_sculpt.cpp` with a number in it, not only "it ran".
6. Nothing slower than before: a dab under 16 ms at 1 M triangles and under 50 ms at 5 M on four cores.
7. The words on the screen are the ones ZBrush users know, with a plain tooltip.

## How the parts fit

- `TriMesh`: points in floats, triangles, and per triangle `mate` (the other half of its quad), `group`
  (polygroup) and `crease` (a bit for each side). `fit()` after adding triangles.
- `Topo`: the same mesh when edges are split, collapsed and turned. It carries group and crease.
- `Session`: owns the mesh while it is sculpted. Surface in pieces ("leaves") of about 3000 triangles; a piece is
  sent to the graphics again when its version goes up. Brushes are one `switch` in `Impl::stamp`.
- `KeptLines` (`lines.hpp`): sharp folds, creases, group borders and rims, found once and asked for the nearest place.
- `voxel.hpp`: the grid under DynaMesh and offset. `Surface`: nearest point on a mesh, also only among faces that
  look the same way.
- `Division`, `Levels` (`levels.hpp`): dividing, and the stack of levels the session keeps.
- App: `sculpt_app.cpp` (strokes, commands, right panel), `sculpt_ui.cpp` (brush palette, tray, keys),
  `sculpt_state.hpp` (settings), `render/src/sculpt_layer.cpp` (drawing).

## Stage 1. Remeshing that keeps detail and edges  (done)

- `dynamesh.cpp` over `voxel` (the grid) and `lines` (`KeptLines`): points of the new faces go onto sharp folds,
  creases, group borders and rims; the rest are settled so that the faces, not only their corners, lie on the old
  surface. Open parts stay open unless `closeHoles`. `detail` adds smaller faces only where they are needed.
  Resolution 16 to 4096, at most 60 M triangles.
- `offset.cpp`: distance measured to the planes of the faces round a place, so edges come out sharp; always watertight.
- Every tool carries `mask`, `group`, `crease` and, where it can, `mate`.
- The view shades sharp edges crisply (`Session::fillPiece`).
- On the panel: Keep sharp edges, its angle, Close holes, Extra detail, about how many triangles it will be.

| `tools/sculpt_bench`, 4 cores | Before | Now |
|---|---|---|
| Rough ball of 1.3 M, DynaMesh 256: mean distance | 0.0122 | 0.0066 (2.2 s) |
| the same at 512 | | 0.0042 (3.9 s, 2.5 M triangles) |
| Bracket at 256: farthest at a sharp edge | 0.337 | under 0.0001 |
| Open leaf at 256 (a rougher one than the bench has now) | closed up, 5.94 off | stays open, 0.22 off at most, rim within 0.12 of a cell |
| Rough ball of 0.3 M, ten times over: mean distance | 0.0241 | 0.0177 (once: 0.0160) |
| Offset of the bracket by 2, -2 and 6 | edges cut off | sharp, watertight, one part |

## Stage 2. Resolution levels and high counts  (done)

- `divide.cpp`: `Division` divides quads by Catmull and Clark's rule and triangles by Loop's, creases held. `Levels`
  keeps, going down, the fine points with the coarse ones they belong to; going up it returns the same numbers where
  nothing changed and lets detail ride on the form where it did. Read `levels.hpp` before touching this.
- `project.cpp`: `projectDetail` (ZBrush's Project All), `creaseByAngle`, `relevel` (a new coarse mesh gets levels with
  the old detail: ZBrush's Freeze SubDiv).
- Session: `divide`, `goTo`, `deleteLower`, `deleteHigher`, `finest`, `replaceAndRelevel`; each one undo step, and undo is
  exact to the bit. Commands `DivideMesh`, `SDivLower`, `SDivHigher`, `SDivLevel n`, `SDivDeleteLower`,
  `SDivDeleteHigher`; D and Shift+D over the view; a slider on the panel.
- With levels, DynaMesh, ZRemesher and Decimate rebuild them; the other whole-mesh tools work on the finest mesh and
  leave one level. Sculptris Pro rests.
- Measured: 85 bytes a triangle in the session; the whole program with 5.2 M triangles 2.0 GB, with 20.9 M 6.3 GB
  (graphics drawn in software, so its memory counts too). A dab at 5.2 M: 1 to 13 ms by its size. Divide 5.2 M to
  21 M: 5 s; down 1 s; up 5 s.

Not done: `ReconstructSubdiv` (levels found in a mesh that came in dense), whole-mesh undo on disk. Not tried: Windows, a
real pen, a real graphics card, the owner's own sculptures.

**What later stages must keep in mind.** While `levels() > 1` the faces may not be added, removed or put in another order
in place: a tool that does goes through `finest()` and `replace()` or `replaceAndRelevel()`. Changing points, masks,
groups and creases in place is fine at any level, and is carried up and down. A new list per point or per face (hidden
faces, layers, morph target) needs a rule for going up and down in `Levels`, and a place in `Session::take` and `give`.

## Stage 3. Hiding, polygroups, creases, masks  (done)

- Hidden faces: a bit per face in the session. They leave their leaf, so drawing, rays and brushes skip them.
  `hide(faces)`, `showAll`, `invertVisible`, `growVisible`, `shrinkVisible`, `deleteHidden`.
- Screen selection: a box or lasso in screen coordinates to faces or points, with "front only". Ctrl+Shift drag shows
  only what is inside, with Alt hides it; Ctrl drag from beside the mesh masks (as ZBrush).
- Groups: from mask, from visible, by loose part, by normal (flood fill to an angle), by crease. A brush that paints
  them. Shown as soft colours over the material when PolyFrame is on.
- Creases: by angle, by group border, clear. Drawn as a heavier line. DynaMesh, ZRemesher, Divide, Decimate and Smooth
  keep them.
- Masks: grow, shrink, by cavity (point normal against the ring's middle, percentile scaled), by smoothness, by border,
  groups or creases, box and lasso.
Passes when: each has a test on a ball or box with known counts; hiding half of 5 M triangles takes under 0.3 s.

Done: all of the list above. `select.cpp` (hiding, masks, groups, creases) over `session_impl.hpp`; the PaintGroup brush
(from stage 5's list) is here already. Panel sections Polygroups, Creases, Visibility, Masking; typed commands are in
`docs/COMMANDS.md`. Ctrl+Shift+drag and Ctrl+drag as above; a Ctrl+Shift click on a face keeps only its group.
Hiding half of 5.2 M triangles: 0.04 s. A dab at 5.2 M: 16 ms at most.

Not done, or different:
- A whole-mesh tool (DynaMesh, ZRemesher, offset and the rest) shows everything again. So does SDiv when the faces
  have gaps. DeleteHidden waits until the other levels are deleted.
- "Front only" takes what is turned towards the eye, also when something else stands in front of it.
- Creases are not saved with the mesh when the sculpt is finished (the model's meshes have no place for them yet).
  Polygroups are, since the work under "Polygroups that keep clear of each other".
- Not tried: the Ctrl and Ctrl+Shift drags with a real mouse or pen (the screen here has none), Windows.

## Stage 4. Mesh tools  (done)

- Thickness: inside, outside, or both. Open surface: the second side is moved so that the wall is measured square to
  the faces, also at folds (least squares over the faces of a point), rim closed or left open. Closed: a shell from
  `offsetSurface`.
- Offset of a part: the unmasked points moved, with a soft edge from the mask, or with a wall round the border.
- Extract: masked faces copied, thickened, as a new part.
- Cut: cap or leave open. Holes: list them, pick one in the view, fill smooth, flat or bulged.
- Weld within a distance with a preview count; unweld at groups, creases or an angle; Mirror and Weld; delete one side;
  symmetrize; split to parts.
Passes when: a 3 mm wall on the bracket measures 3.00 within 0.02 on flat ground; results on closed input are watertight.

Done: all of the list above, in `solid.cpp`; panel sections Thickness and offset, Holes and caps, Modify topology,
Repair; typed commands in `docs/COMMANDS.md`; `MirrorAndWeld` and `Symmetrize` also work on a mesh that is not being
sculpted. The 3 mm wall measures within 0.02 on flat ground, closed and open, inside, outside and both.

Not done, or different:
- A closed shape's second side comes off a grid: its polygroups and creases are not carried to it.
- "Split to parts" ends the sculpt, since there are no parts inside a sculpt yet; each part becomes an object.
- The count of points Weld would join is shown up to 2 M triangles.
- Picking a hole in the view and the panel buttons were not tried with a real mouse.

## Stage 5. Brushes and the feel of a stroke  (done)

New: ClayStrips, Scrape, Fill, ScrapePlanes, ElasticMove (Kelvinlet formula), MoveTopological (reach measured along
the surface), Blob, Magnify, Twist, Relax, PaintGroup. Each is a case in `stamp` and an entry in the names, help,
default strengths, two-letter code and picture.
Settings per brush: falloff curve (smooth, sphere, root, sharp, linear, constant, own), accumulate, auto-mask by part,
group, rim and surface reach, plane offset. Brush settings can be saved under a name.
Passes when: `tests/test_sculpt.cpp`'s "every brush" case runs over the new ones; each picture tells its brush from the rest.

Done: all the brushes listed; Brush section "Stroke feel" (falloff curves with your own, accumulate, auto-mask by
part, polygroup, reach along the surface and open edges, plane offset) and "Saved brushes"
(`sculpt-brushes.txt` in the settings folder); typed commands in `docs/COMMANDS.md`. The 27 pictures differ from
each other by test. `sculpt_bench brushes` times every brush: all dabs are under 4 ms at 1.3 M triangles (first
stamp of ElasticMove 15 ms, start of a by-part stroke 22 ms); under 17 ms at 5.2 M.

Not done, or different:
- At 5.2 M the first stamp of ElasticMove takes about 51 ms, and starting a stroke with "part" on about 0.1 s.
- ElasticMove has its own shape: falloff, focal shift and alpha do not change it.
- The auto-masks do not apply to PaintGroup.
- Settings of a brush last while the program runs; only saved brushes are written to disk.
- New brushes were not tried with a real mouse or pen; strengths are a first guess. Windows not tried.

After it: every brush but Paint group follows `Dab::strength`, which is the pen's pressure (`app/src/pen_pressure.hpp`:
softness, and even steps along a stroke). `pen_touch.cpp` hears pens through Windows Ink and, while a mesh is sculpted,
through Wintab. `AKRITI_PEN_TEST=0.3` makes the mouse a pen on Linux. An alpha is shared by all brushes unless
`SculptSettings::oneAlpha` is off. Not tried with a real tablet yet.

## Stage 6. The screen  (done)

- Brush icons: 64 px pictures drawn by our own code: a small clay form with the stroke on it in the accent colour, one
  colour for each family (add, level, move, mask), the way Blender groups them. Not traced from Blender or ZBrush.
  Look in `core/src/sculpt/preview.cpp`.
- Left: a slim tool column of brush families, two wide when dragged wider, as the new ribbon's left side does. Top: size,
  strength, falloff, add or subtract, symmetry. Right: sections in ZBrush's order: Subdivision, DynaMesh, ZRemesher,
  Decimation, Modify Topology, Thickness and Offset, Holes and Caps, Polygroups, Creases, Visibility, Masking,
  Deformation, Repair, Display.
- F and drag for size, Shift+F and drag for strength (Blender), beside ZBrush's S, U, O. PolyFrame moves to Shift+W.
- The owner sees a picture of the layout before it replaces today's.
Passes when: every tool is reachable on a 1366 x 768 screen, and in the light, dark and glass looks.

Done, and the usual screen since the owner saw it (`SculptNewScreen` goes back to the one before):
brush icons drawn by `brushIcon` (blue adds, orange levels, yellow moves, purple masks); a tool column of eleven
families where the left toolbar was, one or two wide, with the others of a family on a second click or right-click;
a Sculpt tab in the ribbon (after Mesh) with the brush numbers, stroke, alpha, material, symmetry, geometry, mask
and view tools (on another tab the numbers go back over the view); the sculpt panel, in ZBrush's order, takes the whole
right side while sculpting, in place of Layers and Properties (asked for by the owner); F and Shift+F drag size and strength; Shift+W shows the faces. Seen at 1366 x 768 in light, dark and glass.

Not done, or different:
- F was Frame: on the new screen Frame is the top button and the keypad's dot.
- The Brushes wall is no longer opened by itself; B still shows all brushes.
- The screen as it was before is still in the code; remove it once the new one has been used for a while.
- Not tried with a pen, on the Surface, at other display scales, or on Windows.

## Stage 7. Whole-form tools and reversible detail  (done)

Sliders for smooth, relax, inflate, polish, polish by features (groups and creases held), sharpen, noise, bend, twist,
taper, stretch: a function over all free points with one undo step. Morph target (store, switch, morph brush). Layers: a
list of point offsets with a strength each, tied to one topology and dropped with a warning when it changes. Gizmo that
moves unmasked points. Surface noise from the alphas we have. Project from another object.

Done: `deform.cpp`; panel sections Deformation, Gizmo and projection, Morph target, Layers; a Morph brush; typed
commands in `docs/COMMANDS.md`, and `DeformMesh` for meshes not being sculpted. `sculpt_bench forms`, 1.3 M
triangles: every slider under 0.7 s; a step of the gizmo on the whole mesh 60 ms.

Not done, or different:
- Deformation sliders apply when let go, with no preview while dragging.
- The gizmo works along the world's X, Y and Z and sits at the middle of the unmasked points; it cannot be moved by
  itself. Dragging an arrow was tried with a virtual mouse; turning and sizing, and a pen, were not.
- Layers and the morph target are not written into the file; they end with the sculpt. They are dropped when the
  faces change (DynaMesh, ZRemesher, Sculptris Pro, levels) and Undo brings them back.
- Project from another object takes all other meshes shown; there is no picking of one.
- No file format or ZBrush/Blender layer import. Windows not tried.
- While this stage was tested, `nesting: more threads than sheets work together` (sheet nesting, not part of sculpt
  and not changed on this branch) failed in most runs here: its result depends on timing. The rest of the suite passed.

## Stage 8. ZRemesher  (done)

- `quadflow.cpp` (`quadFlow`), written from "Instant Field-Aligned Meshes" (Jakob and others, 2015): only four-sided
  faces, in rows that run along the form. Behind the ZRemesher button, `ZRemesher n` while sculpting and the
  `ZRemesher` command. Quads off still makes triangles with `remesh`.
- Closed forms stay closed. Sharp edges, creases, rims and polygroup borders (unless let go) are lines the faces run
  along. The mask, groups and creases come along; with *Keep the detail as levels*, or levels already there, the
  result is the coarse level and finer ones take the detail back.
- Dense meshes are thinned first by taking out short sides (`thin`), which is much quicker than decimating.
- Odd points that stand together take each other away (`Tidy`). Where the form reaches past the new faces, as at a tip
  or a thin rim, a point goes out to it (`settle`). A count more than 7 % off is put right with a second run.
- On the panel: target with Half, Same and Double; Adaptive size; more or fewer faces where masked; Keep polygroup
  borders; Both sides alike (made on one side and mirrored, about the axes of symmetry that the form has); guide lines
  drawn on the form.

| About as many faces asked of both | Four-sided, `remesh` | `quadFlow` | Points with four sides, `remesh` | `quadFlow` |
|---|---|---|---|---|
| Ball, 3 000 | 81 % | 100 % | 71 % | 96 % |
| Bracket, 2 000 | 88 % | 100 % | 86 % | 97 % |
| Open leaf, 2 000 | 75 % | 100 % | 66 % | 93 % |
| Rough ball of 1.3 M, 10 000 | 79 % | 100 % | 70 % | 97 % |
| the same, time | 10 s | 4 s | | |

Left: keeping the points of a border exactly as they were (Freeze borders); fewer odd points still, as ZBrush's own has
on large smooth forms.

## Polygroups that keep clear of each other  (done)

- `BrushSettings::wrap` (*Wrap round the other groups*, `WrapGroups [gap]`): a stroke works on the polygroup it began on;
  the other shown groups stand still and nothing it moves can pass through them. ZBrush's own brushes only hold the
  other groups (Mask By Polygroups); there, only the cloth simulation keeps pieces from passing through each other.
- `contact.cpp`: the still faces near the brush are copied into a small tree for each leaf. A point that would cross
  one stops a gap before it and slides on along it (it holds by friction, more so for Move and its kind, so that a pull
  closes round what is in the way); points of a finer still surface push large faces off; a face that still cuts or
  passes over something goes back towards where it was. So what did not overlap before a stroke does not after it.
- Works between loose parts, between groups of one surface, on open sheets from both sides, and at a mirror when its two
  sides are different groups. Points inside another closed part as the stroke begins move freely, so that they can be
  brought out; `Session::liftClear` (`GroupLift n`) raises a group that sinks in a little until it rests on the others.
- The list of polygroups on the panel: names, colours, sizes, hide, add and paint, merge the ticked ones, tick in the
  view. Several meshes opened together are a group each, under their objects' names.
- `DynaMeshOptions::apart` (*Keep polygroups apart*): pieces of different groups are not fused.
- Polygroups and their names are kept with the object (user text `SculptGroups`) and in `.3dm` files. The file has one
  for each face, so a quad whose halves are in two groups comes back in one. Whatever changes the mesh's faces while
  nothing is being sculpted makes them invalid, and they are then left out.
- Measured on four cores, two balls touching (without wrapping in brackets): 1.4 M triangles, ClayBuildup 22 ms a dab,
  56 at most (2 and 4), Move 16 ms, 67 at most (5 and 5); 5.3 M: 37 and 35 ms, 129 at most. The worst found: ClayBuildup at 80 % with a brush nearly as
  large as the form, at 0.4 M: 140 ms, 500 at most.
- Where a pull closes round something the lip is as thin as the faces allow, so on a coarse mesh it looks ragged.

Not done, or different:
- The gizmo, the Deformation sliders, layers, morph target, going up or down levels and an AI's `SculptStroke` do not
  look out for other groups.
- With radial symmetry, copies in different groups are not kept apart from each other.
- The other groups never give way; only what is worked closes round them.
- Windows and a pen not tried.

## Beside the model  (done)

`sculpt::InModel` (`core/src/sculpt/in_model.cpp`) holds the session together with the object it belongs to:
- `keep` writes the work so far into the document without ending anything. All sculpting between two changes by others is
  one undo step, "Sculpt" (`commitQuiet`). A changed mask or level alone writes nothing; changed polygroups go into
  the object's user text, without an undo step of their own when nothing else changed.
- `follow` takes over what others did to the object: `Session::movePoints` where the faces are the same, `replace` where
  not (mask and groups from the nearest place of the old mesh, unless the object came with groups for its new faces). It notes the document's step among the strokes, by
  `Document::undoStamp`, so that `undo` and `redo` go through both in their order.
- `enter` and `discard` are coming in and throwing away. A sculpt that was left rests in `SculptState::resting`.

The app's side is `app/src/sculpt_visit.cpp`. The AI waits only while a stroke or a gizmo drag is under way
(`AiScreen::busy`); `AiScreen::prepare` keeps before a tool looks, `pump` follows after it. A command typed or pressed
while sculpting runs beside the sculpt; when it turns out to need the mouse, the sculpt is left (`sculptTried`).

Not done, or different:
- Creases, levels and layers are not written into the file; they last until it is closed. Resting sculpts
  beside the last one are let go past 1 GB, oldest first, with a word about it.
- Scripts have no brush strokes, and cannot reach levels, mask or polygroups.
- Creases are not carried over to new faces from outside. Windows not tried.

## Later

Booleans and knife inside sculpt mode, insert meshes, curve tubes, several parts at once, cloth, painting, retopo brush.
Left out unless asked: hair, UV and texture maps.

## Order and handing over

3, then 4, 5 and 7, then 6 (its layout is shown to the owner as a picture before it replaces today's). One builder on the
branch at a time. 8 comes last, by the author of stages 1 and 2, once that builder has finished. Nothing goes to `main`
and no release is made without the owner's yes.
