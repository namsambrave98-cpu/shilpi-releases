# release: setup.exe, setup tests, web updates (PAUSED by the user, 2026-12-24 02:19Z)

Branch `release` on main fa8d0a1. Fetch: `git fetch release.bundle release`.

Done
- packaging/windows: design-studio.nsi, make_setup.sh, release_setup.sh (+prune_dlls.py), test_setup.sh.
- In-app updates: ai/src/update.cpp, app/src/update_ui.cpp; Help > Check for updates. Version and
  address are -DAKRITI_APP_VERSION / -DAKRITI_UPDATE_URL. No host chosen yet (the owner's choice).
- Setup tests: 34 of 34 passed in Wine (before the last two small test additions and DLL pruning).
- One real update in Wine worked: 0.1.0 found, downloaded, restarted as 0.2.0 (before DLL pruning).
- Linux ctest: link, render, python pass; core 424 of 429 (5 fail: CageEdit etc., OCCT 7.6; the
  sketch branch reports the same without touching core). Update tests are among the passes.

Not done
- Rerun test_setup.sh after DLL pruning; run akriti_tests.exe (OCCT 8) under Wine.
- Click through every screen and nested view (only start screen and Updates window seen).
- Feedback sheet; list of what only a real PC can prove; upload to the shared drive folder.
- Sketch branch needs WebView2: setup already checks for it when WebView2Loader.dll is shipped.

Findings so far
- Wine cannot compile the Direct3D shaders (black window); use AKRITI_GRAPHICS=vulkan in tests.
  Direct3D drawing is therefore unproven without a real PC.
- Run Wine with `env -i` here, and 64-bit only, or it aborts.
- Setup is unsigned; app has no icon; README in the current zip mentions test exes it does not hold.

## Wound up 2026-12-24 ~02:50Z (replaces the PAUSED notes above)
- Final setup: akriti-cad/release/Design-Studio-Setup-0.1.0.exe, sha256 303ce800bdb42decb75ac6279813d6dcb87d1ae488edc2f911494c3883128926
  (main fa8d0a1 + this branch; no update address built in; unsigned).
- Does NOT hold: Sketch, Sculpt, nesting, mesh-to-STEP (own branches, not merged).
- akriti_tests: 429/429 on Linux and on the Windows build under Wine. The 5 earlier failures were the
  random-answers test leaving remembered command options to later tests (fixed in this branch).
- Setup tests 35/35 (before that last test-only fix). Final file installed and opened a real DWG under Wine.
- Skipped at the owner's word: click-through of every screen.
- Drive connector refuses files over about 7 MB: setup not uploaded; feedback sheet is in the shilpi folder.
- To merge: one-app task takes branch `release`. Rebuild after merges with release_setup.sh and rerun test_setup.sh.
- Open: where to host updates (the owner's choice; nothing may be published without the owner's yes). OV signing
  about USD 150-300 a year; SignPath is free for qualifying open source (learn.microsoft.com code-signing-options).
- Real PC still needed for: Direct3D drawing, SmartScreen/antivirus, pen and touch, screen scaling, printers.

## 03:10Z: rebased onto main 1c8103a (rename). Fetch: git fetch release.bundle release
- make_setup.sh <Design-Studio-windows-{x64,arm64}.zip> <version> <out.exe> branches/release/licenses
  makes either setup (ARM64 one refuses Intel/AMD PCs). test_setup.sh takes the x64 zip: 35/35 on 1c8103a.
- The user asked (timeline, 03:04Z): once mesh-to-STEP is done, setups for Surface and Intel, no nesting.
  Waiting for the coordinator's note with the merged commit. If `release` is merged into that build,
  the zips carry web updates too and only make_setup.sh is needed.

## 03:50Z: 0.2.0 setups built from main 83ad7ef (release branch is merged into main)
- akriti-cad/release/Design-Studio-Setup-0.2.0-Intel-AMD.exe (sha256 70733b41...) and -Surface.exe (52b6c4e2...).
- Made with: packaging/windows/make_setup.sh <zip> 0.2.0 <out> <licences> (branches/release/licenses; no GCC file for ARM).
- test_setup.sh on the x64 zip: 35/35. Installed x64 setup starts under Wine; Sketch shows the no-WebView2 message there.
- ARM64 setup not run (no ARM machine; refuses Intel PCs with exit 3, checked on the 0.2.0 trial build).
- New feedback sheet "Shilpi 0.2.0 feedback sheet" in the shilpi folder. Setups too big for the Drive connector.
