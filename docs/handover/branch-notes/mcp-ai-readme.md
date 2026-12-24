mcp-ai branch: headless CLI and MCP on one core, for 2D, 3D, BIM, pages and node graphs. Commit fbc7eda.
It holds main abc371f (one app, properties panel, toolbars) and the earlier MCP and AI panel work.
Take it in with: git fetch mcp-ai.bundle mcp-ai && git merge FETCH_HEAD   (on abc371f this is a fast-forward)

What is new
- MCP: three tools (get_model, run_script, see_view) in place of fourteen. A script is JavaScript, run by QuickJS inside
  Akriti, with no reach to files, network or other programs. The questions for connecting and for files stay.
- akriti-cli: script, eval, help, model, see, and --live for the open window. On Windows it is part of akriti.exe as before.
- New library: QuickJS-ng 0.18.0 (MIT), fetched by CMake with a fixed checksum. Its line is in THIRD_PARTY_LICENSES.md;
  its LICENSE text belongs in the zips' licence folder.

For the Windows builds
- bin/akriti-mcp.exe and "bin/Akriti for Claude.mcpb" must be in the zips again: the tool list changed, so the old pack is out
  of date. The files in windows-arm64 and windows-x64 are the new ones.
- akriti-dwg.exe beside akriti.exe also serves akriti-cli.

Shared files changed: app/CMakeLists.txt, app/src/ai_screen.*, cli/main.cpp, cmake/AkritiDependencies.cmake, core/CMakeLists.txt,
core commands.hpp, draft/engine.*, draft/display.hpp, draft/file.cpp, onefile.cpp (a repeated include taken out), tests/test_flows.cpp,
README, docs. New in core: draft/files.* (drawing files without a window).
Tested: four test sets on Linux; a real window with stand-in AI apps; akriti-cli.exe x64 under Wine, without its 3D pictures.
Not tested: ARM64 (compiles and links), the whole Windows app with this branch, a real AI service.
Guides: docs/CLI.md, docs/AI.md. Examples: examples/house.js, examples/variants.js.
