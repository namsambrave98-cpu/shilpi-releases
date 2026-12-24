# Properties panel (branch properties-panel)

Bundle: properties-panel.bundle (needs main 1e384d8b; includes the mesh branch's commit 0c66fb1). Head in HEAD.txt.

## What it adds
- app/src/properties_panel.{hpp,cpp}, prop_rows.hpp: pages as in Rhino (Object, Material, Texture mapping, Text/Dimension,
  Hatch, Light, Detail, Clipping plane, Block, User text, BIM; View, Layout, File with nothing picked).
- core: Object::isocurves, castsShadows, receivesShadows (.akr and .3dm, MatchProperties); isocurve lines in tessellate
  (segmentEdge 0 = not an edge). render: shadow flags in Rendered and Render.
- Changed: App::propertiesPanel moved out of app.cpp; MaterialsPanel::objectProperties -> materialPage/mappingPage;
  LayersPanel::objectProperties now draws table rows, plus sectionProperties; lightProperties, clipping and
  annotation parts restyled; Viewport properties window shows the View page.

## Tests
420 core cases: 415 pass; the same 5 fail on unchanged mesh 0c66fb1 on this machine (OCCT 7.6.3: CageEdit, SubD x2,
Radiate, command fuzz/alias). New: tests/test_properties.cpp. Render, python, link pass.
Not done: Windows build and Wine run, a try on a 200 % screen, opening the .3dm in Rhino.

## For the merge
Likely conflicts if other branches touched app.cpp/app.hpp, app/CMakeLists.txt, tests/CMakeLists.txt, docs/USER_GUIDE.md.
