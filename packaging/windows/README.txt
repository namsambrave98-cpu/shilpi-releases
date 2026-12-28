Design Studio for Windows 10 or 11, 64-bit
Test version

Start it from the Start menu or the desktop shortcut.
This is a test build. Work on copies of your drawings, never the only copy.
Tell us what you find: fill in FEEDBACK.txt in this folder.

The app has four screens, chosen at the top right: Draft 2D, Model 3D, BIM and Sketch.
  Draft 2D  type L, PL, C, TR, O, F, H, DLI, LA ... or use the ribbon. Ctrl+O opens DWG or DXF.
  Model 3D  type a command (Box, Cylinder, Loft ...) or pick a tool on the left.
            Middle-click opens the radial menu. The Sheets tab makes sheets and exports PDF.

Updates: this test version does not look for updates yet. Run a newer setup over it.
To remove: Windows Settings > Apps > Design Studio > Uninstall. Your drawings and settings stay.

Graphics: Direct3D 12, falling back to Vulkan. To force one, set the environment
variable AKRITI_GRAPHICS to dx12 or vulkan.

Licences: Design Studio is Apache 2.0. Parts it uses are listed, with their licence texts, in
share\design-studio\THIRD_PARTY_LICENSES.md and share\design-studio\licenses. OpenCASCADE (LGPL 2.1
with exception) is linked as separate DLLs; source: https://github.com/Open-Cascade-SAS/OCCT
