# Grasshopper with Design Studio

Design Studio can use Grasshopper definitions (`.gh`, `.ghx`) that run in the Rhino on the
same computer. Their sliders and other inputs show in Design Studio, curves and surfaces
of the model go in, and the result stays in the model and follows every change.
Design Studio needs no Rhino for anything else, and its own nodes work beside this.

## Using it

1. **View > Grasshopper** (or type `Grasshopper`) opens the window.
2. The first time, press **Add the plug-in to Grasshopper**. It puts one file,
   `AkritiLink.gha`, in Grasshopper's Components Folder. Restart Rhino if it was open.
3. Press **Start Rhino with Grasshopper**, or open Rhino and type `Grasshopper`.
4. Choose a definition that is open there, or **Open a definition...**.

- **Sliders, toggles, value lists, panels** change in both places at once.
- **Geometry inputs** (Point, Curve, Surface, Brep and Geometry parameters with nothing
  wired in, and the *Get ...* components): select objects and press **Use selection**.
  The input follows those objects when they change. The definition's own geometry is
  not touched, and **x** goes back to it.
- **Result**: what Grasshopper previews, or only the outputs set up on purpose when the
  definition has any (*Context Bake*, *Context Print* or groups named `RH_OUT:...`).
  Inputs in groups named `RH_IN:...` come first. Panels that show a value are listed too.
- The result is on the layer *Grasshopper*. **Bake** keeps a copy as ordinary objects.
- When Rhino closes, the last result stays. A saved model remembers the file and its inputs.

Commands: `Grasshopper`, `GrasshopperOpen <path>`, `GrasshopperPlayer <path>` (runs a file once and keeps its result as ordinary objects), `GrasshopperUse <name>`,
`GrasshopperSet <input> <value>`, `GrasshopperInput <input>`, `GrasshopperBake`, `GrasshopperOff`.

Not yet: meshes in the result (Design Studio has no mesh objects), lists of numbers as
inputs, Graph Mappers and other special inputs (they stay in Grasshopper), and
Grasshopper 2 files.

## Why a plug-in

| Route | What decides it |
|---|---|
| **Rhino.Inside** | Loads Rhino into Design Studio's own process. Rhino 9 on Windows on ARM is an x64 program run by Windows' emulation (Dale Fugier of McNeel, forum, October 23, 2026), and an ARM64 program such as Design Studio cannot load x64 code. |
| **Rhino.Compute / Hops** | A second, hidden Rhino. It uses the normal licence on a Windows PC, but McNeel's forum has open reports of a hidden Rhino and an open one taking the licence from each other, and of solutions coming back empty when that happens. It also cannot show the definition while it runs. |
| **A Grasshopper plug-in of our own** | Runs in the Rhino that is already open, as any plug-in does. Plug-ins need no ARM version. One file serves Rhino 8 and 9. |

Sources, read December 22, 2026: McNeel's Compute FAQ, the Rhino 9 system requirements and
"Moving to .NET Core" guides, and the forum threads "Rhino 9 on ARM", "Several headless Rhinos
on one licence take the licence from each other" and "Rhino.Inside voids the license of my open Rhino".

The plug-in uses only the published Grasshopper and RhinoCommon SDKs. It sets inputs the way
Rhino.Compute's own source (MIT) does.

## How the two talk

`link/` in Design Studio and `tools/grasshopper/Shared` in the plug-in. Design Studio listens on
127.0.0.1 only, on any free port, and only once the Grasshopper window has been opened.
It writes `grasshopper-link.json` in the user's own Design Studio folder with the port and two keys
made fresh each time. The plug-in shows the first key and Design Studio answers with the second, so
neither talks to a program that cannot read this user's files. The file goes when Design Studio closes.

Each frame is `AKL1`, two 32-bit lengths, JSON, then bytes. Geometry is `.3dm` data written for
Rhino 8, in millimetres one way and the Rhino file's units turned into millimetres the other way.

| From Design Studio | |
|---|---|
| `list`, `open {path}`, `watch {id}`, `unwatch {id}` | definitions |
| `set {id, serial, inputs}` + bytes | changed inputs; objects carry the user text `akriti.input`, `akriti.index` |
| `outputs {id, hidden}`, `solve {id}` | |

| From Grasshopper | |
|---|---|
| `documents {list}`, `opened {id}`, `closed {id}`, `error {text}` | |
| `definition {id, name, path, inputs, outputs, other}` | sent when it differs from the last one |
| `result {id, applied, ms, counts, notes, values}` + bytes | `applied` is the last `set` it includes; objects carry `akriti.output`, `akriti.path`, `akriti.index` |

While a solution runs, newer slider values replace older ones, so only the latest is solved.
A result is placed without an undo step of its own; undo takes back what you did, and the result follows.

## Building and testing the plug-in

    cd tools/grasshopper/AkritiLink
    dotnet build -c Release                                  # AkritiLink.gha, for Rhino 8 and 9
    dotnet build -c Release -p:Rhino=9.1.26315.13001         # the same source with Rhino 9's SDK

`tools/grasshopper/CheckSdk` checks a built plug-in against another Rhino version's SDK.
`tools/grasshopper/StandIn` is a pretend Grasshopper that runs the plug-in's own connection,
message and geometry code where there is no Rhino:

    AKRITI_GH_STANDIN="dotnet <folder>/akriti-gh-standin.dll" build/linux-x64/bin/akriti_link_tests

`-DAKRITI_GRASSHOPPER_PLUGIN=<path to AkritiLink.gha>` puts the plug-in in the installed folder
(`share/design-studio/grasshopper/`), where the app looks for it.

What the stand-in cannot show is `AkritiLink/GrasshopperHost.cs`, the part that calls Grasshopper
itself. `tools/grasshopper/SURFACE_TEST.md` is the check for that.
