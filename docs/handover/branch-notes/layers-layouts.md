# layers-layouts: stage 3 (clipping planes, printing model views and to a printer)

Takes in main 95e2ea5. Every test passes on Linux.

New files: app/src/clip_ui.cpp, print_window.cpp, printer.{hpp,cpp}. printer.cpp is GDI and comdlg32 only (already linked);
it passes a syntax check with MinGW but has never run. The same check passed for clipping, sections, layout_print and plot_json.
Shared files touched: app.cpp (two calls), shell.cpp (sidePanel: contents now in a child window; before, the scroll bar moved and the
contents did not, so anything below the edge was out of reach), command_options.cpp, viewport.cpp, shaders.hpp, io_3dm_plot.cpp.

- Clipping planes: ClipOptions on Object::clip (views and details, objects, layers, depth, label), key "clip" per object in .akr;
  in .3dm Rhino's own fields. A new plane cuts only the view it is drawn in, as in Rhino (AllViews=Yes for all). Up to 8 per view.
- ViewContext.pane and ViewInfo.pane say which model view (Top, Front, Right, Perspective = 0..3; -1 not said).
- Print (Ctrl+P): model view by view, extents or window, paper, scale, place; -PrintView for scripts. Destination PDF or, on Windows, a printer.

To try on Windows: Print > Printer > Microsoft Print to PDF, on an A3 layout with a shaded detail. Measure the scale and look at the
hatches, the text height and the picture.

Not here: text and dimensions as .3dm annotations (transform-drafting). Nothing has been opened in Rhino itself.
