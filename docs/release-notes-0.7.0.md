- **Structural, a new screen for steel detailing:** set out for people who know Tekla Structures. Grids, columns, beams, braces and plates with Indian, European and American sections; bolts, welds and cuts; numbered connections that follow their members; marks, workshop drawings, cutting files (DSTV and DXF), lists and IFC. This is a first version and does no design checks: an engineer must check the connections before anything is made.
- **BIM, Revit's layout:** Revit's tabs, tool names and two-letter keys, with a Modify tab and an options bar for what is selected. The old tabs are under View > User Interface > Interface.
- **BIM, services:** water, drainage, power, lighting and air each on their own layer and plan. Pipe and duct types with fittings and valves, risers, isometric views, checks that offer the fix, and take-offs. The sizes are indicative: an engineer has to check them.
- **Nesting, Split Bent:** on the Parts tab, cuts strongly bent strips in two so that they nest tighter, with an arrow and a notch at the joint. You set how many, and the shortest piece. *Join Again* puts them back.
- **Nesting:** strips pack tighter, and *Use as Sheet* on several parts no longer closes the program.
- **Mesh to STEP (the Wrap tab):** follows dense scans much closer, keeps thin lips and tips, throws no patches far off the form, and no longer closes on dense scans.
- **Large files:** saved about twice as fast and several times smaller, and they open sooner. Large 2D and 3D drawings take much less memory, and STEP export of many objects is much quicker.
- **AI apps and the AI tab:** can work with everything in Structural and draw building services in BIM. The AI tab suggests what to ask, and a right click has *Ask AI about this*. An AI app that may only look can no longer change anything.
- **Fixed:** on Windows, ellipsoids and other free-form shapes could be measured a little short, and a script whose command failed could close the program.

**Before you share files:** 0.6.3 and older cannot open an `.ish` file saved by 0.7.0. For someone who has not updated, use **Save as** and pick *Design Studio 0.6.3 and older* (`.akr`). Your older files open as before.

**Which file:** `Intel-AMD` is for most Windows PCs, `Surface` for PCs with an ARM processor such as the Surface Pro 11. Keep the BIM box ticked if you use BIM. `Mac-AppleSilicon` is for Macs with an M1 or newer; it has no BIM, and the first start needs **Open Anyway** under System Settings > Privacy & Security.

**Updating from 0.5.1 or older:** the update button cannot fetch a file this large. Download the setup below for your PC and run it once.
