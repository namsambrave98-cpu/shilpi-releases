Branch grasshopper-link at 887ec6d, on top of main fcf93b8. Notes for the session that merges it, not instructions.

- Dry-run merges with layers-layouts (b4df3e5) and mcp-ai (d466089): no conflicts.
- Shared files changed: CMakeLists.txt, app/CMakeLists.txt, app/src/app.cpp (7 lines), app/src/app.hpp (2 lines),
  cmake/AkritiInstall.cmake, core/include/akriti/document.hpp + core/src/document.cpp (commitQuiet, restoreCounter),
  core/include/akriti/io.hpp + core/src/io_3dm.cpp (3dm in memory), core/src/io.cpp (the notes fix, same lines as mcp-ai),
  tests/CMakeLists.txt, THIRD_PARTY_LICENSES.md, docs/USER_GUIDE.md.
- Packaging: put plugin/AkritiLink.gha at share/akriti/grasshopper/AkritiLink.gha in both Windows folders (or beside akriti.exe).
  The app's "Add the plug-in to Grasshopper" button looks there. Akriti links ws2_32 now.
- Windows: link/src/loopback.cpp and app/src/gh_setup.cpp compile with MinGW x64; a full Windows or ARM64 build was not made here.
- The mcp-ai branch has its own local connection (named pipe, text lines). This one carries blocks of geometry; the two can
  become one later, there is no clash of names.

Update 23:3xZ: 4a197f1 on top of main a743ae9 is one small fix in app/src/keymap.cpp (typed Grasshopper commands were cut at the first space). Not needed for the Surface test.
