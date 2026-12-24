# nesting: 2D true-shape nesting and the Nesting screen (ready to merge)

Branch `nesting`, rebased on main 83ad7ef. Fetch: `git fetch nesting.bundle nesting`.
Tell the one-app task: merge this into the next Windows version.

New: core/src/nesting.cpp, core/include/akriti/nesting.hpp, core/src/draft/nest_job.cpp and
draft/nest_job.hpp, core/src/draft/commands_nest.cpp, app/src/draft/nesting_screen.{hpp,cpp},
tests/test_nesting.cpp, tests/test_nest_job.cpp, tools/nest_bench/, docs/NESTING.md.
Touched: core and app CMakeLists.txt, tests/CMakeLists.txt, draft engine (registerNest),
app/src/draft/ui.hpp, ui.cpp, icons.cpp, THIRD_PARTY_LICENSES.md (sparrow, MIT). No new library.

In the app NEST opens the screen and -NEST is the typed command; headless sessions keep NEST.

Tested: full Linux build (OCCT 7.6.3) and all 475 tests pass. Screen clicked through under Xvfb;
a real 792-part drawing read through From Drawing and nested. New and touched files pass
MinGW x64 -fsyntax-only (ui.cpp not checked: needs the OCCT Windows headers).

Not done: no Windows build or run of this branch; ARM64 not compiled; DXF/DWG import and export
from the screen not tried (they use akriti-dwg as Open and Save do); file windows not tried
(none on the Linux test machine); no common-line cutting, lead-ins, remnant stock, odd-shaped
sheets or sheet priority.
