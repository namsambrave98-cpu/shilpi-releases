# The test that needs a real Rhino

About ten minutes, on Windows with Rhino 8 or 9. It writes one file outside Akriti's folder:
`%APPDATA%\Grasshopper\Libraries\AkritiLink.gha`. Deleting that file undoes it.
Save any open Rhino work first, because Rhino has to be restarted once.

Write down for each step: worked, or what happened instead.

1. **Plug-in.** Open Akriti, type `Grasshopper`, press **Add the plug-in to Grasshopper**.
   Expect: "The plug-in is in Grasshopper's folder."
2. **Connect.** Press **Start Rhino with Grasshopper**. Expect within a few seconds of Grasshopper
   opening: "Connected" with the Rhino version in Akriti, and "Akriti is connected to Grasshopper."
   in Rhino's command line. If not: does Grasshopper show a loading error for AkritiLink?
3. **A small definition.** In Grasshopper place a Curve parameter, a Unit Z, a Number Slider
   (0 to 1000) wired into Unit Z, and an Extrude taking both. Set the Curve to a curve drawn in
   Rhino. Save it as `akriti-test.gh`. In Akriti pick it from the list.
   Expect: the slider and "Curve", and the extrusion in the model.
4. **Slider both ways.** Drag it in Akriti: the surface follows and the slider moves in Grasshopper.
   Drag it in Grasshopper: Akriti follows. Note the "Solved in" time and whether dragging feels live.
5. **Geometry in.** Draw a curve in Akriti, select it, press **Use selection**. Expect the extrusion
   on that curve, at the right size. Move the curve: it follows. Press **x**: the Rhino curve is back.
6. **Full recalculation.** With the Akriti curve in use, press F5 in Grasshopper. Expect the result
   to stay on Akriti's curve. Save the `.gh`, close and reopen it: it still has the Rhino curve.
7. **Units.** In a Rhino file in metres, check that a 1 m curve comes to Akriti as 1000 mm.
8. **A real definition**, a copy of one with Python components. Note its inputs, whether the result
   is right against Rhino's own preview, the time, and anything listed as "Only in Grasshopper".
9. **Close and return.** Close Rhino: the result stays in Akriti. Start Rhino again: the definition
   opens again and the slider values set in Akriti come back.
