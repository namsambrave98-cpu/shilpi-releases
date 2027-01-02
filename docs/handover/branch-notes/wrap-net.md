# Wrap: one net over a whole scan (branch feature/wrap-net)

Meshes of more than 50,000 triangles go to `wrap::surfaces` (core/src/wrap*.cpp) from `autoSurface`; smaller ones and
`layout()`/`fit()` use the former engine. `AutoSurface Method=Old` forces it.

## Steps
1. `wrap_even.cpp`: one sheet, pinched points split, small holes closed, long sides split, patch size from how it bends.
2. `wrap_coarse.cpp`: coarse triangles by local steps that carry every point along; paired and split into quads.
3. `wrap_relax.cpp`: every point's place on the patches, settled across patch borders.
4. `wrap_net.cpp`: one linear solve for all control points (conjugate gradients); ten cells along a patch side.
   Last, `finer()`: patches with ripples, on a ridge that stands off the mesh, or where the surfaces leave it, get twice
   the cells and are fitted again, two rows held towards the rest. A group is kept only if it is better and its normals
   do not swing much more sharply (a fine net can follow every facet of a crumb of rough mesh).
5. `wrap_shell.cpp`: one bicubic spline face per patch, edges and corners shared; closed parts become solids.

## Traps met
- A point of a border must be given its place on a side directly; searching the quarters of a triangle can lose it.
- Border points have to pull in every direction, or the edge of the surface strays.
- Number the unknowns once; soft ties belong in the preconditioner; divide fairness by cells^4.
- The command mends a mesh before wrapping. For this engine it must not cut out crossing faces (`takesScanEngine`): the
  flat fills showed as square marks. Normals at crossings come from the sound points round them instead.
- Flat fitting of a few sharp points bunched in one place put a crumple in the surface; only sharpness that runs on counts.
- Narrow rims vanish when the bend is averaged over and over; most of the early bend is kept, or ripples show there.
- The engine's own result and the command's differ (mending): judge the STEP that the command writes.
- An open edge bends at a corner of three patches unless asked to run straight there too; it folded a flap out below.
- A fold that turns over gently passes a check of neighbouring normals: compare with the way the mesh faces.
- A narrow ridge running across large patches ripples. No measure of the mesh's bend tells where beforehand, so the
  net is fitted, looked over (`ripples`), and laid again with smaller patches there.
- Any change to how patches are laid moves faults somewhere else. Laying again to cure a fault made new ones, so the
  net that stays is mended in place (`spoiled`, then the end of `solve`): points left off are given to the fit again.
- Judge a point where the surface is closest to it, not at its own spot, which can lie far along the surface.
- A slight edge beside a flat face leaves dents. Marking it sharp before the patches are laid moved faults elsewhere:
  the points beside it are straightened after laying (`Even::rounded`, `straighten`), so the layout does not change.

## Left
- Folds inside a mesh are not patch borders yet, so they are rounded over about one cell.
- The line where the plinth meets the body comes out a little ragged in close-up, 1 mm or so. A crisp one wants a patch
  border there, which folds patches at the ends of the line.
- A point where hundreds of triangles meet (the middle of a modelled disc) leaves a small pinch.
- Patches meeting three or five at a corner are not exactly tangent: a few faint creases a few centimetres long.
- At FollowForm .42 a crumple on one ear of the test scan stays, with finer cells too; the report names it.
- The screen mesh takes up to 32 steps along a patch side where the surface turns sharply (`bunched` in tessellate.cpp:
  blended normals within about 1 degree each way). Close up, marks of 3 to 5 cm can still show under an eyelid and
  above the plinth.
- With a sharp light, very faint ripples show along the two hair ridges of the test scan in a much finer drawing too, so
  they are in the surfaces.
- `layout()` still shows the former network.
- STEP file is about one and a half times that of other wrapping programs.
- Not built or run on Windows.
