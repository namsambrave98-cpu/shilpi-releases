# Branch toolbars: the left panel follows the picked tool tab
Head 392aed8, one commit on top of mesh 0c66fb1. Bundle holds origin/mesh..toolbars.
Fetch: git fetch toolbars.bundle toolbars
Files: app/src/{toolbars.cpp,toolbars.hpp,toolbars_ui.cpp,icons3d.cpp,options.cpp,shell.cpp,app.hpp}, docs/USER_GUIDE.md, tests/test_toolbars.cpp.
Merge notes: BarLayout has picked/follow/shownIn()/pick(); App::toolbarTicks() is new. The sets are toolbars named "Make ...", in no group.
A command added to a tab or a set needs an icon in icons3d.cpp (q curves take 4 points).
Tested on Linux only (Xvfb): 1,151 mouse clicks on every tab, left set and flyout, each ran its command (a click starts it; results were not checked).
toolbar, render, link and python tests pass. In a full akriti_tests run here, 5 of 419 core tests fail (CageEdit, a SubD move, SubD shapes, draft alias/cancel, random answers) although core/ is untouched; CageEdit passes on its own, so it may depend on test order. Worth checking before a release.
Not built for Windows.
