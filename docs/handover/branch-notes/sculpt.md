# sculpt2: ZBrush-like Sculpt (round two, after the 0.2.0 test)

Commit 74c368b on branch `sculpt2`, on top of main 83ad7ef. Fetch: `git fetch sculpt2.bundle sculpt2`.
Status: built and tested on Linux. Not merged, not in any Windows build.

- New: app/src/sculpt_ui.cpp, core/src/sculpt/solid.cpp, core/src/sculpt/preview.cpp.
- Shared files touched: app.hpp, keymap.cpp (sculptKeys call before the command line, new app
  commands), shell.cpp ("Brushes" panel), app/core CMakeLists. Rest is sculpt-only files.
- Tests: 461 of 461, render 6 of 6. MinGW x64 syntax check of the sculpt files passes; no Windows link.
- Tried live under Xvfb: brush palette and letters, brush wall, stroke/alpha/material pickers,
  right-click menu, S slider, Shift+F, cut and cap, hollow, show/close holes, set 6 M triangles, Done.
- Not tried: real pen, Surface, Direct3D, a desktop PC (ZBrush not looked at; worked from
  Maxon's and Autodesk's docs), real sculptures.
- ZRemesher is still simpler than ZBrush's (no quad flow along the form). No subdivision levels.
- Memory: about 4 GB for 5 to 6 M triangles. The command allows 20 M; untried above 6 M.

---
Round one (merged into main 83ad7ef):

# sculpt: ZBrush-style Sculpt tab on the Model 3D screen

Commit 80dbb95 on branch `sculpt`, on top of main fa8d0a1. Fetch: `git fetch sculpt.bundle sculpt`.
Status: built and tested on Linux. Not merged, not in any Windows build.

## New files (own folder, no conflicts expected)
core/src/sculpt/, core/include/akriti/sculpt/, core/src/sculpt_commands.cpp, app/src/sculpt_app.cpp,
app/src/sculpt_state.hpp, render/src/sculpt_layer.cpp, render/include/akriti/render/sculpt_layer.hpp,
tests/test_sculpt.cpp. No new libraries.

## Shared files touched (watch these when merging)
app: app.cpp, app.hpp, icons3d.cpp, keymap.cpp, onefile_app.cpp, pen_touch.cpp/.hpp, shell.cpp,
toolbars.cpp, toolbars_ui.cpp. core: builtin_commands.cpp, commands.hpp. render: viewport.cpp/.hpp
(LiveLayer hook). Plus CMakeLists.
Two changes outside sculpting:
- core/src/tessellate.cpp: no wire edges for meshes with more than 600000 edges.
- render/src/gpu.cpp: asks for the adapter's maxBufferSize. Without it a mesh over about 4.5M
  triangles is not drawn (256 MB default).
Strings still say Akriti where the surrounding code does; take them in the rename to Design Studio.

## Tested
- 7 sculpt tests pass. Full suite 428 of 433; the 5 failures (CageEdit, SubD) also happen without
  this work and pass when run alone (order dependent). Render tests 6 of 6.
- Live app under Xvfb: brushes, SnakeHook with symmetry, Sculptris Pro, alpha + DragRect, DynaMesh,
  ZRemesher, polyframe, Done, undo after Done, 2.6M and 5.2M triangles.
- MinGW x64 syntax check of the new code and pen_touch.cpp passes. No Windows link or run.

## Not tested
Real pen pressure and eraser, the Surface (ARM64), Direct3D drawing, any Windows build, import of a
user's own alpha picture, and the user's real sculpture files (none received).

## Speed (4-core cloud Linux, no graphics card)
5.2M triangles: enter Sculpt 6 s; a brush dab 30 to 65 ms (Smooth up to 130); DynaMesh about 6 s;
decimate to 10% 24 s; remesh to 8k 25 s; close holes 6 s; app used about 4 GB of memory.
1.3M triangles: a dab 5 to 30 ms; DynaMesh 5 s on 2.6M input; decimate 4 s.

## For the Mesh Doctor / mesh-to-STEP task
core/include/akriti/sculpt/trimesh.hpp has: report, weld, removeDegenerate, splitNonManifold, orient,
removeSmallParts, boundaryLoops, closeHoles, cleanUp, decimate, remesh, dynamesh, Surface (nearest
point). The repair wizard is left to that task.
