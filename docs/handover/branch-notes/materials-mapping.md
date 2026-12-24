# Materials and texture mapping: ready to merge

Branch `materials-mapping`, commit f518c2a, on top of main 95e2ea5. Bundle: materials-mapping.bundle (needs main 95e2ea5).

## What it adds
- Materials: panel tab, editor (colour, gloss, metallic, reflectivity, transparency, lacquer, sheen, glow; six texture slots), library of
  about 70, drag onto objects, by object, by layer, by face. All patterns are drawn by Akriti's own code; no outside pictures ship.
- Texture mapping: planar, box, cylindrical, spherical, surface, custom, unwrap; channels; size, place, repeat, offset, rotation; match,
  remove; handles in the views; UV editor; grain that turns with the part.
- Rendered view: colours come out as chosen (new tone curve), glass, shadows, no stray grid lines.
- .3dm: materials (Rhino physically based), pictures embedded, mappings and face materials, both ways.
- 28 of 79 commands of the parity list's rendering group (was 1). Not there: Render and its window, sun, lights, environments, ground
  plane settings, snapshots, animation, decals, BakeMapping, AssignBlankTexture, SelMappingWidget, DownloadLibraryTextures.

## Shared files changed
- core: include/akriti/{commands,document}.hpp, src/{commands,document,io,io_3dm,io_3dm_plot,builtin_commands,layer_commands}.cpp, CMakeLists.txt
- render: include/akriti/render/viewport.hpp, src/{viewport.cpp,shaders.hpp}, CMakeLists.txt
- app: CMakeLists.txt, src/{app.cpp,app.hpp,shell.cpp,icons3d.cpp,keymap.cpp,gumball.cpp,layers_panel.cpp}
- tests/CMakeLists.txt, tests/test_layers.cpp, tools/parity_rhino.py, docs/{COMMANDS,USER_GUIDE}.md, docs/parity/RHINO_COMMANDS.md
- `showSideTab_` has a number of its own for the Materials tab (App::kMaterialsTab), so the other tabs keep theirs.
- `ImGuiIO::ConfigDragClickToInputText` is on: one click on a number box types.

## File format (.akr)
New: "materials" table, "pictures" (base64), layer "material" is now a material id, objects have "material", "faceMaterials" and "mapping".
Files from before are upgraded when opened. An Akriti from before this branch opens new files without the materials. New `.akm`: one material.

## Tests
All pass on Linux: core 302 cases, render 1, link 4 (1 skipped, as before), python 5. Mappings are checked against openNURBS's own evaluation;
the .3dm round trip is checked with and without Akriti's notes in the file. By hand in the app: panel, sliders and undo, patterns, picture
picking, layer assignment, mapping boxes and handles, UV editor, save, open, export, import.
Not checked: a Windows build, speed on the Surface (about 80 ms a frame here with no graphics chip), and opening the .3dm in Rhino itself.

## Seen on the way, not touched
- Command line: when a space ends an answer and the next letter comes in the same frame, that letter is lost (typing "all" gives "ll").
  Seen with a robot typing at 45 ms a key and 12 frames a second.
- tools/check_core_portability.py flags core/src/draft/lisp_draw.cpp:19 (`#include <windows.h>`), from main.
