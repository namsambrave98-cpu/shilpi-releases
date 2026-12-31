Design Studio for Windows on ARM64 (test build)
========================================

This build runs natively on ARM64 Windows PCs such as the Surface Pro 11
(Snapdragon X). The folder runs as it is; nothing needs installing.

1. Unzip the whole folder somewhere you can write to, for example Documents\Design Studio.
2. Open bin\design-studio.exe. Windows may warn that the app is from an unknown
   publisher, because this test build is not signed. Choose "More info", then "Run anyway".
   Design Studio was called Shilpi until now (and Akriti before that); your files, settings and shortcuts carry over.
3. This is version 0.7.0. The app has five screens, chosen at the top right: Draft 2D,
   Model 3D, BIM, Structural and Sketch. Changed since 0.2.0:
   - Scaling in one direction keeps flat faces flat.
   - Command options can be picked by their underlined letter, then Space. Offset, Curve
     Boolean and the drawing shapes have more of Rhino's options.
   - ImportRhinoShortcuts brings in your Rhino shortcuts and aliases.
   - Draft 2D and Model 3D share one set of dimension styles; Hatch previews as you go.
   - Sculpt has a brush wall, materials, Shift+F mesh view, offset and thickness.
   - Reverse has a Reverse engineering window that estimates its settings from a tolerance.
   - Sketch can copy to the clipboard at 1x or 2x, and "Sketch on view" grabs sharper pictures.
   Draft 2D works like GstarCAD: type L, PL, C, TR, O, F, H, DLI, LA ...
   or use the ribbon. Ctrl+O opens a DWG or DXF. The first save keeps your original beside it
   as a .bak file. Until you trust it, try it on copies of your drawings.
   Save writes a DWG from Draft 2D and a Rhino 7 file (.3dm) from Model 3D.
   In Model 3D, type a command at the bottom (Box, Cylinder, Loft ...) or pick a tool on the left.
   Middle-click opens the radial menu. The Sheets tab makes drawing sheets and exports a PDF.

Quick checks from a Command Prompt in the bin folder:
  design-studio-cli.exe run ..\share\design-studio\examples\cabinet.txt -o cabinet.3dm
                              builds the example cabinet and saves it for Rhino

This build was cross-compiled with llvm-mingw. Graphics go through WebGPU on
Direct3D 12 (wgpu-native built for ARM64). Python scripting is not in this
build yet.

Graphics: Design Studio uses Direct3D 12 and falls back to Vulkan if Direct3D 12 finds no
graphics card. To choose, set AKRITI_GRAPHICS=vulkan (or dx12) before starting it.

Licences: Design Studio is Apache 2.0. OpenCASCADE is LGPL 2.1 with an exception
(texts in share\design-studio\licenses); its source is at
https://github.com/Open-Cascade-SAS/OCCT (tag V8_0_0), built with the small patch
in Design Studio's cmake/patches folder. wgpu-native is MIT or Apache 2.0; the LLVM C++
runtime (libc++, libunwind) is Apache 2.0 with LLVM exceptions. Other parts are
listed in share\design-studio\THIRD_PARTY_LICENSES.md.
The DWG part (bin\design-studio-dwg.exe) is built on ACadSharp and the .NET runtime, both MIT, and PdfPig, Apache 2.0
(texts in share\design-studio\licenses). Keep it in the same folder as design-studio.exe.
Scripts for AI apps run in QuickJS-ng, MIT (text in share\design-studio\licenses).
