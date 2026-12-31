# Third-party components

Every component below is open source and may be installed and used on any
number of computers at no cost. None of them limits commercial or in-house use.

| Component | Version | Licence | How it is used | Obligations |
|---|---|---|---|---|
| [OpenCASCADE Technology](https://dev.opencascade.org) | 7.6 – 8.0 | LGPL 2.1 with the OCCT exception | Geometry kernel, STEP/IGES/STL | Linked **dynamically** (shared libraries / DLLs). If you distribute a modified OCCT, publish those changes. |
| [openNURBS](https://github.com/mcneel/opennurbs) | commit 3f83e25 (Dec 2026) | MIT | Reading and writing `.3dm` | Keep the copyright notice. MinGW builds compile a patched copy (cmake/patches); the patch only changes build tests and adds small CRT shims. Bundles zlib (zlib licence) and FreeType 2.6.3 (FreeType licence, used for fonts on Linux/macOS). |
| [Lapin](https://github.com/Ciuntuc-BIM-Studio/lapin) | pinned in `lapin-addon/PIN` | MIT | The BIM add-on: built by `lapin-addon/` as a program of its own, not linked into Design Studio | Keep its licence with the add-on. Its own parts carry their notices (see Lapin's README). |
| [Sweet Home 3D free models](https://www.sweethome3d.com/import-models/) | 1.9.3, seven libraries | CC0 1.0, CC BY 3.0, CC BY 3.0 US, Free Art 1.3 (by model) | Furniture and fixtures of the BIM library: downloaded and converted by `library/models.py`, not kept in git | Ship `CREDITS-models.md` with them. Free Art models stay under that licence. |
| [BIMCraft](https://github.com/IPedrax/BIMCraft) Revit reader (`bimcraft-rvt`, with code from [rvt-rs](https://github.com/DrunkOnJava/rvt-rs)) and IFC writer (`bimcraft-core`) | fixed commit in `tools/rvt/Cargo.toml` | Reader Apache-2.0; writer MIT OR Apache-2.0 | `design-studio-rvt`, a program of its own that Design Studio runs to open Revit files | Ship `tools/rvt/NOTICE` and `LICENSE-APACHE-2.0` with it. Its Rust dependencies are permissive, but for `smartstring` (MPL-2.0+, unchanged). Revit's format has no public specification: see docs/LAPIN.md, Revit files. |
| [RvtIO](https://github.com/IOExtend/RvtIO) and [IOScene](https://github.com/IOExtend/IOScene) | 0.10.0, 0.1.2 | MIT, © 2026 mahach666 | Reading Revit families (`.rfa`), in the BIM add-on's module `revitfamily` | Keep the notices (the module's `NOTICE.md`). Holds the Liberation fonts, SIL OFL 1.1. |
| [OpenMcdf](https://github.com/ironfede/openmcdf) | 3.4.0 | MPL 2.0 | The container of `.rfa` files, for RvtIO; a library file of its own, unchanged | Say where its source is; changes to its files would have to be published. Lapin's own licence check takes permissive licences only, so the patch names this one there. |
| [SharpZipLib](https://github.com/icsharpcode/SharpZipLib), [Bouncy Castle](https://github.com/bcgit/bc-csharp) | 1.4.2, 2.7.0 | MIT | Decompression and checksums, for RvtIO | Keep the notices. |
| [wgpu-native](https://github.com/gfx-rs/wgpu-native) | v29.0.1.1 | MIT or Apache 2.0 | WebGPU: Direct3D 12, Metal, Vulkan | Keep the copyright notice. Prebuilt release, verified by SHA-256 in `cmake/WgpuNative.cmake`. |
| [Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2) | 1.0.4402.50 | BSD 3-Clause | Windows only: shows the Sketch screen in the window | Keep the notice; it is installed as `share/akriti/licenses/webview2-LICENSE.txt`. The web view itself is part of Windows. Fetched and verified by SHA-256 in `cmake/WebView2.cmake`. |
| [Dear ImGui](https://github.com/ocornut/imgui) | docking, commit 59cd7ca | MIT | Desktop user interface | Keep the copyright notice. |
| [GLFW](https://www.glfw.org) | 3.4 | zlib | Windows and input | Keep the notice in source distributions. |
| [pybind11](https://github.com/pybind/pybind11) | 2.13 | BSD 3-clause | Python bindings | Keep the copyright notice. |
| [CPython](https://www.python.org) | 3.9+ | PSF licence | Embedded scripting | Keep the licence text when shipping the Python runtime. |
| [nlohmann/json](https://github.com/nlohmann/json) | 3.11.3 | MIT | `.akr` documents and graphs | Keep the copyright notice. |
| [Osdag section database](https://github.com/osdag-admin/Osdag) | commit fd1a7d8 | LGPL 3.0 | Indian steel section tables, converted by `library/steel/build_steel.py` into `library/steel/profiles-is*.json` and built into the program | Keep the licence texts (`library/steel/LGPL-3.0.txt`, `GPL-3.0.txt`) and say where the data is from; the converted tables stay in the source. |
| [BOLTS](https://github.com/boltsparts/BOLTS) data files | commit 05a2acd | LGPL 2.1 or later | European steel section tables, `library/steel/profiles-en-*.json` | As above (`library/steel/LGPL-2.1.txt`). |
| [FreeCAD BIM profile presets](https://github.com/FreeCAD/FreeCAD) | commit 225df54 | LGPL 2.1 or later | American and British beam and column sizes, `library/steel/profiles-us-w.json`, `profiles-uk-ub.json` | As above. |
| [OpenSKP](https://github.com/iamahsanmehmood/openskp) | commit dbaf1b1 (26 Dec 2026) | MIT, © Ahsan Mehmood | Reading SketchUp `.skp` files (its C++ reader, linked in) | Ship the copyright notice and licence (`share/design-studio/licenses`). An independent reading of the format, not from or endorsed by Trimble or SketchUp. |
| [miniz](https://github.com/richgel999/miniz) | commit 77d0dce | MIT | The zip inside `.skp` files, for OpenSKP, and packing `.ish` files | Keep the copyright notice. |
| [stb_image, stb_image_write, stb_truetype](https://github.com/nothings/stb) | commit 2186693 | MIT or public domain | Pictures, PNG snapshots, letter shapes in drawings | None. |
| [QuickJS-ng](https://github.com/quickjs-ng/quickjs) | 0.18.0 | MIT | Runs the scripts of AI apps and design-studio-cli | Keep the copyright notice. |
| [ACadSharp](https://github.com/DomCR/ACadSharp) | 3.8.67 | MIT | Reading and writing DWG and DXF, in the separate helper program `design-studio-dwg` (tools/dwg) | Keep the copyright notice. Includes CSMath and CSUtilities by the same author, MIT. |
| [PdfPig](https://github.com/UglyToad/PdfPig) | 0.1.16 | Apache 2.0 | Reading PDF pages, in `design-studio-dwg` | Keep the licence and notice. |
| [SCOWL word lists](http://wordlist.aspell.net) (Debian `wamerican` and `wbritish`) | 2020.12.07 | permissive, several notices | `share/words/english.txt`, the words the spelling check knows | Keep the notices, in `share/words/LICENSE.txt`. |
| [.NET runtime](https://github.com/dotnet/runtime) | 8.0 | MIT | Packed inside `design-studio-dwg` so nothing has to be installed | Keep the copyright notice. |
| [libcurl](https://curl.se/libcurl/) | the system's own | curl licence (MIT style) | The AI tab's web requests on Linux and macOS; Windows uses its own WinHTTP | Keep the copyright notice if it is shipped with a build. |
| [doctest](https://github.com/doctest/doctest) | 2.4.12 | MIT | Unit tests (not shipped) | None. |
| [rhino3dm](https://github.com/mcneel/rhino3dm) | 8.17 | MIT | The stand-in for testing the Grasshopper link (not shipped) | None. |
| [Mono.Cecil](https://github.com/jbevain/cecil) | 0.11.6 | MIT | `tools/grasshopper/CheckSdk` (not shipped) | None. |

## Methods carried over

`core/src/nesting.cpp` follows the method and parts of the code of
[sparrow](https://github.com/JeroenGar/sparrow), MIT:

> MIT License. Copyright (c) 2025 Jeroen Gardeyn, KU Leuven
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of this software
> and associated documentation files (the "Software"), to deal in the Software without
> restriction, including without limitation the rights to use, copy, modify, merge, publish,
> distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
> Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or
> substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
> BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
> NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
> DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

Parts of the 2D drafting follow the method and parts of the code of
[CADCraft](https://github.com/storytold/cadcraft) and its
[craft-libs](https://github.com/storytold/craft-libs), used here under the MIT licence they offer beside Apache 2.0:

- `core/src/draft/shx.cpp`: reading SHX fonts and running their pen programs (craft-shx).
- `core/src/draft/text.cpp`: how paragraphs, tabs and stacked figures of formatted text are laid out (mtext.rs, para.rs).
- `ai/src/toolbox_check.cpp`: which checks of outlines, loops and unused things are offered to scripts.
- `tools/dwg/Writer.cs`: the list of things other programs refuse in a DWG, no code.

> MIT License. Copyright (c) 2026 ArtCraft Team and the CADCraft contributors. The permission and warranty text above
> applies to it in the same words.

Build-time only: CMake (BSD 3-clause), Ninja (Apache 2.0), vcpkg (MIT).

Not used, on purpose:

- **Diligent Engine** — its Metal backend is under a commercial licence.
- **Parasolid, ACIS, Rhino SDK/RhinoCommon** — closed, per-seat licences.
  The optional Grasshopper plug-in (tools/grasshopper) is built with McNeel's published SDK
  packages and runs inside the user's own Rhino; none of McNeel's files are part of Design Studio.
- **Qt** — a candidate for a later, more polished UI shell under LGPL 3; not
  used yet.
