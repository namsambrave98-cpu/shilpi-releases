# draft-dims (commit abcfacde, 6 commits on main 83ad7ef3)
Fetch: `git fetch dimensions.bundle draft-dims` (needs 83ad7ef3).
What changes for the user
- 2D dimensions and leaders are the 3D ones: same questions, options, styles and drawing code (`drafting::draw`). One list of annotation styles for both screens; a dimension drawn on one screen is a real, editable one on the other. DLI, DAL, DAN, DRA, DOR and the rest still start them; the old pick-anything dimension is SMARTDIM.
- 2D HATCH shows the area under the cursor filled before the click. Its window changes pattern, even lines and tiles, solid, gradient, colour, background, transparency, layer, scale (Fit), angle, origin, islands, gaps, order; all picked so far follows at once. HATCHEDIT, or a double click, opens the same window on a hatch. -HATCHEDIT asks on the command line as before.
- Every 2D object can have its own transparency; read from and saved to DWG, and plotted in PDFs. Hatch backgrounds too.
Merging
- With command-testing (9a190890) one conflict, in core/src/draft/commands_draw.cpp: HATCH, GRADIENT and BOUNDARY moved to the new commands_hatch.cpp. Keep cmdCurveBoolean and its add(...) line from there, and leave out the three add(...) lines of HATCH, GRADIENT, BOUNDARY and the old fill()/cmdBoundary code.
- rhino-keys, sculpt2, mesh-to-step-2, sketch-capture: no conflict with this branch (tried one at a time).
- The DWG helper (tools/dwg) changed: publish it again for both Windows builds. An older helper loses backgrounds, transparency and the dimension settings.
- New files: core/src/draft/note.cpp, core/src/draft/commands_hatch.cpp, core/include/akriti/draft/note.hpp, app/src/annotation_rows.hpp, app/src/draft/dim_panel.cpp, app/src/draft/hatch_panel.cpp, tests/test_draft_dims.cpp.
- Engine: Ask::quiet (options taken but not shown), Ask::snaps = false (no object snaps for that point).
Checked
- All 470 core tests on Linux; window tried by hand on Linux on both screens and with four real drawings, which come back from a DWG save with no difference; PDF of a real floor plan.
- Compiles for Windows ARM64. NOT tried on Windows, on the Surface, or by opening the saved DWGs in GstarCAD.
Known limits
- An arc length dimension is saved to DWG as a block. Text and hatches are still changed in 2D only.
