# BIM is Lapin

[Lapin](https://lapinbim.com) is a free, open-source (MIT) BIM modeller built on IFC. On Windows the
BIM tab shows Lapin itself, unchanged, inside Shilpi's window. Shilpi carries none of its code.

Where Lapin is looked for: `LAPIN_EXE`, `lapin\Lapin.exe` beside Shilpi, then Lapin's own install
(`%LOCALAPPDATA%\Lapin`). Without it, and on Linux and macOS, the BIM tab is Shilpi's own tools.

Switching carries the model:

- Into BIM: the BIM objects go to Lapin (`SendToLapin`), when something changed.
- Out of BIM: Lapin's elements come back (`GetFromLapin`), walls with their openings, as one undo step.

Surface and other ARM64 PCs: Lapin has an x64 build only, which Windows 11 runs under emulation.

Limits of this first version:

- Never run on Windows yet.
- Deleting an object in Shilpi does not delete it in Lapin.
- Only BIM objects cross over (those with an IFC class).
- The two files are separate: save the Lapin project from Lapin.
- Another port than the usual ones: set `LAPIN_PORT`.

Code: `app/src/lapin_screen.cpp` (the window), `app/src/lapin_workspace.cpp` (the switch),
`link/src/lapin.cpp` and `lapin_commands.cpp` (carrying the model).
