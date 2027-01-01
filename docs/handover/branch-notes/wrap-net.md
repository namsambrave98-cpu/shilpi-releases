# Wrap: one net over a whole scan (branch feature/wrap-net)

Meshes of more than 50,000 triangles go to `wrap::surfaces` (core/src/wrap*.cpp) from `autoSurface`; smaller ones and
`layout()`/`fit()` use the former engine. `AutoSurface Method=Old` forces it.

## Steps
1. `wrap_even.cpp`: one sheet, pinched points split, small holes closed, long sides split, patch size from how it bends.
2. `wrap_coarse.cpp`: coarse triangles by local steps that carry every point along; paired and split into quads.
3. `wrap_relax.cpp`: every point's place on the patches, settled across patch borders.
4. `wrap_net.cpp`: one linear solve for all control points (conjugate gradients); ten cells along a patch side.
5. `wrap_shell.cpp`: one bicubic spline face per patch, edges and corners shared; closed parts become solids.

## Traps met
- A point of a border must be given its place on a side directly; searching the quarters of a triangle can lose it.
- Border points have to pull in every direction, or the edge of the surface strays.
- Number the unknowns once; soft ties belong in the preconditioner; divide fairness by cells^4.

## Left
- Folds inside a mesh are not patch borders yet, so they are rounded over about one cell.
- A few patches turn back on themselves where two sheets meet in a narrow valley.
- A point where hundreds of triangles meet (the middle of a modelled disc) leaves a small pinch.
- `layout()` still shows the former network.
- STEP file is about one and a half times that of other wrapping programs.
- Not built or run on Windows.
