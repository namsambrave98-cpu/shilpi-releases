# sketch: the Sketch screen inside Design Studio

Branch `sketch` (433ee5b) on main fa8d0a1. Fetch: `git fetch sketch.bundle sketch`, then merge.

## What it adds
- A fourth screen, Sketch, beside Draft 2D, Model 3D and BIM (tabs on both top bars; command SketchBoard).
- "Sketch on view" button (and View menu, command SketchOnView): the view in front, or the 2D drawing
  area, arrives in a new sketch as a locked View layer with a Notes layer above, red ink.
- The sketch page is app/sketch/ (same page as the web test, plus js/host.js, Copy picture, and saving
  to Downloads). Installed to share/akriti/sketch.
- Windows: app/src/sketch_screen_win.cpp shows it with WebView2. cmake/WebView2.cmake fetches
  Microsoft.Web.WebView2 1.0.4402.50 from nuget.org (BSD 3-Clause, SHA-256 checked). bin/WebView2Loader.dll
  must ship beside akriti.exe (cmake --install does it; a release script that prunes DLLs must keep it).
- Sketches are kept per person in the settings folder (sketch-view/), not yet inside the .akr file.

## Likely merge points
shell.cpp (tabs moved into App::screenTabs), draft/ui.cpp (top bar), app.cpp (frame, setPersona),
onefile_app.cpp (changeScreen), app/CMakeLists.txt, cmake/AkritiInstall.cmake, keymap.cpp.

## Checked
- Windows x64: compiles and links with no new warnings (MinGW). NOT run: Wine aborts on this machine,
  and the web view has never opened on a real Windows. ARM64: not built.
- Linux: app run on a virtual screen: tabs, Sketch on view from 3D and 2D, back to 3D. There the page
  opens in the browser. Render tests pass (6). akriti_tests: 421 of 426; the 5 that fail are in core,
  which this branch does not touch (OpenCASCADE 7.6 here).
- Page: a frozen view arrives, red stroke on Notes, Copy picture, PNG save, both sketches kept after reload
  (headless Chromium with a stand-in for the web view).

## To check on Windows (Surface)
1. Sketch tab opens the page inside the window; the tabs above still work.
2. Pen pressure and tilt, two-finger pan and zoom, colour wheel spin.
3. Sketch on view from a 3D view and from a 2D drawing.
4. Copy picture, then paste into WhatsApp. Export PNG lands in Downloads.
5. Draw, close Design Studio at once, reopen: the last strokes are there.
6. Importing a PDF needs the internet (its reader is loaded from a website).
