# mesh-to-step round 3 (on top of round 2)

Branch `mesh-to-step-3`, one commit c6902f5 on 261ff1a. Merge round 2 first, then
`git fetch mesh-to-step-3.bundle mesh-to-step-3`. HEAD in HEAD.txt.
- Up to 18 control points per patch side (adaptive steps 6, 8, 10, 14, 18; held lower only for very large networks).
- Stray points: 0.5% of the mesh's points may lie beyond the tolerance and are not chased (Outliers option, panel slider; 0 = off).
- Files: reverse.hpp, reverse_auto.cpp, reverse_commands.cpp, reverse_panel.{cpp,hpp}.
- Linux: builds; akriti_tests 460/460 on c6902f5. Not built for Windows.

---

# mesh-to-step round 2 (after the user tested 0.2.0)

Branch `mesh-to-step-2` on main 83ad7ef. Fetch: `git fetch mesh-to-step-2.bundle mesh-to-step-2`. HEAD in HEAD.txt.
(Round 1, mesh-to-step.bundle 4ac3217, is already in 0.2.0.)

## What changed
- New window: app/src/reverse_panel.{cpp,hpp}, command ReverseEngineer (first button of the Reverse tab).
  Stages in order, every value on Auto from the tolerance and editable; stages run beside the app with Cancel.
- Auto estimate (ReverseEstimate), grid stage (ConstructGrids), Adaptive/Constant fitting, G1/G0 choice.
- No patch limit (ran 109,508 patches, STEP written).
- Deviation colours now show (coloured parts, no wires): render/src/viewport.cpp, one condition.
- Stages mend a copy of a faulty mesh themselves.
- Shared files touched: app/CMakeLists.txt, app.cpp, app.hpp, icons3d.cpp, onefile_app.cpp, toolbars.cpp,
  reverse_*.cpp/.hpp, render/src/viewport.cpp. Sculpt round two also edits some of these.

## State
- Linux: builds; akriti_tests 460/460. Window clicked through under Xvfb.
- Not built for Windows. Not compared with Wrap on the user's PC yet (under way, may bring another round).
- About 4% of patches on a detailed head fold over in tight spots (hair, creases).
