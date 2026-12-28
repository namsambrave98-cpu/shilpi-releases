# Handover (24 December 2026)

Everything needed to carry on with Design Studio from a new machine or a new Claude account is in this
repository. Nothing here depends on earlier chats or files.

## Continue from another Claude account

1. In that account, connect GitHub at <https://claude.ai/connect-github> (to push, the GitHub user
   needs write access to this repository).
2. Start a Claude Code session or project on this repository.
3. First message, for example: "Read CLAUDE.md and docs/handover/HANDOVER.md, then ..."

Contributors: start with `CONTRIBUTING.md`.

## Where things stand

- Version **0.3.0**, the source of the 0.3.0 builds (commit `1cda258`) plus this handover and the release scripts.
- Developed 22 to 24 December 2026. History: `CHANGELOG.md`, branches: `docs/handover/BRANCHES.md`.
- Linux: builds, unit tests pass. Windows x64 0.3.0 was cross-built; its tests passed under Wine.
- **0.3.0 has not been run on a real Windows PC by its builders.** An installed 0.2.0 did start on a
  Surface Pro 11. 0.3.0's ARM64 build has never been run.
- Setup files and update lists for 0.3.0 were made (not in Git; see BUILD_AND_RELEASE.md).

## Open, in order

1. **Release v0.3.0** is on this repository with both setups, both update lists and the patch, but was
   marked "pre-release" when this was written, so the app's update check does not see it. Edit the
   release, untick "pre-release", then check the app's Updates window.
2. **Flickering bars under Direct3D 12** (0.3.0 and 0.4.0, GeForce RTX 5070 Ti, driver 591.86): dark and white
   bars across the whole window, moving with it, seen in phone photos but not in screen captures. The same drawing
   under Vulkan was clean. Worked around: Automatic picks Vulkan on RTX 50 cards, and Options > View > Graphics
   chooses by hand. The cause in Direct3D 12 (swap chain or driver) is not known. Not tried: a newer driver,
   wgpu's other Direct3D presentation path, whether other RTX 50 cards flicker at all.
3. **Crash dragging a gumball scale handle on an already scaled cube** (0.2.0, in `libTKG3d`). Not
   reproduced on Linux; a test was added. Retry on Windows.
4. **Windows checks never done** (0.3.0): one-way scaling, DXF/DWG import and export from the Nesting
   screen, the Sketch screen (WebView2, pen pressure, clipboard), printing to a real printer, opening
   saved `.3dm` in Rhino and `.dwg` in GstarCAD, the Grasshopper link with real Rhino
   (`tools/grasshopper/SURFACE_TEST.md`), Direct3D drawing, screen scaling, SmartScreen.
5. **Freeze seen once on the Surface** with an early build: likely fixed (views share shaders, long ones
   compile in the background) but not proven. If it returns, read `startup-log.txt`.

## Known limits, by area

- **Mesh to STEP:** not compared with Geomagic Wrap on real sculptures; about 4% of patches on a
  detailed head fold in tight spots. Wrap 2021 defaults, for reference: patches auto or target 100; grid
  resolution 20, repair intersections; adaptive fitting, max 18 control points, tension 0.25, outliers
  0.5%; contour curvature sensitivity 70, separator sensitivity 60. Wrap also has Shuffle/Relax/Repair
  tools for editing the layout.
- **Sculpt:** plan and state in `docs/SCULPT_PLAN.md`. ZRemesher is simpler than ZBrush's; about 2 GB of memory for
  5 M triangles and 6.3 GB for 21 M; never tried with a real pen.
- **Nesting:** the Ribbons and Surfaces modes (`nesting_curves.cpp`, `docs/NESTING.md`) were tried on real jobs with
  their own test program only, on Linux x64. Never tried: the mode chooser on the Nesting screen, Windows, ARM64,
  and the full test suite since they were added. On about 500 strips, 8-minute runs differed by a third of a sheet
  from one to the next. The test "more threads than sheets work together" passes or fails by chance on a slow machine
  (it did before the modes came too): it wants a short last sheet after 6 seconds. No odd-shaped sheets,
  remnants, common-line cutting, lead-ins, sheet priority or Solid Edge import. UI reference:
  `docs/research/solid-edge-nesting-ui.md`.
- **Sketch:** sketches are not stored in the `.akr`; PDF import needs the internet; Procreate import
  never tried with a real file.
- **Redline / revision layer** (pen over a frozen view): concept only,
  `docs/research/redline-concept.html`. Open: pen test first? sketch pages in v1? marks in the model file?
  which graphic tablets (may need Wintab)? Design study: `docs/research/sketch-design/`.
- **Rhino parity:** `docs/parity/RHINO_COMMANDS.md`. Left: digitizer-arm commands and a few others
  (block attributes, BakeMapping, ExportRuiFile, GrasshopperPlayer, LimitReferenceModel, AcadSchemes,
  and some whose behaviour is not known well enough). "Has" does not mean every option: Fillet,
  Chamfer, Curve, OffsetSrf and others were never gone through for missing options.
- **Setup** is unsigned and the app has no icon.
- **Windows builds have no Python.** The MSVC presets and CI have never run.
- Layout pages of the 2D and 3D sides are still separate.

## Ideas for later

- Tablets and phones: `docs/ROADMAP.md` phase 6.
