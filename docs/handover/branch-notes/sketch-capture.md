# sketch-capture: copy button in Sketch, sharper view grabs

Branch `sketch-capture` (5ce5510) on main 83ad7ef. Fetch: `git fetch sketch-capture.bundle sketch-capture`, then merge.
User ask: Dec 24 "timeline" message (Sketch part only).

## What it adds
- Sketch page: clipboard button beside Export, with a 1x / 2x button. 1x = screen's long side in pixels
  (at least 1920), 2x = double (max 8192). Copies the selection, else the artboard, else the whole drawing.
  Ctrl+C too. Choice kept in prefs.copyScale.
- "Sketch on view" now renders the view again at the chosen size instead of screen size (3D) or a cut-out
  of the window (2D, removed: sketchFromScreen, shotWanted_ == 3).
- Small arrow beside "Sketch on view" (3D and 2D top bars): size list (screen/at least Full HD, 1920,
  2560, 3840; setting `sketch.size`), pick a view, all views together, or drag a frame on screen.
- 2D: DraftUi::shot renders the drawing alone (no crosshair, grips, UCS icon).
- ViewportRenderer::pictureScale keeps the on-screen grid spacing in enlarged pictures (also affects
  the other users of App::pictureOf, such as copy view picture and save view picture).
- Grabs are Design Studio's own views, not other programs' windows.

## Likely merge points
app.cpp (frame(), viewport(), host wiring), app.hpp, shell.cpp (screenTabs), draft/ui.cpp (top bar),
draft/view.cpp, select_tools.cpp (prefs), render/viewport.{hpp,cpp}. rhino-keys may touch shell.cpp/app.cpp.

## Checked
- Linux app on a virtual screen: active view (1920x1089), all views together, 3D frame at 4K, size
  setting kept after restart, 2D drawing (1920x957), 2D frame, layout sheet; screen unchanged after.
- akriti_render_tests 6/6. Page tests: copy at 1x/2x, Ctrl+C, setting kept after reload, no errors
  (clipboard was a stand-in).
- Windows x64 cross-build compiles and links. Not run on Windows: real clipboard in WebView2 and Surface
  screen size are untested.
