# Design Studio and AI

There are two ways to work with an AI in Design Studio. Both use the same tools and the same
rules, and both work in every mode: sketching, 2D, 3D (solids, surfaces, SubD, meshes, sculpting, Push Pull, nodes) and BIM. For work without a window see [CLI.md](CLI.md).

- **From Claude Desktop, Claude Code or another AI app**, through `design-studio-mcp`, a small
  program beside Design Studio. It speaks MCP, the common way AI apps use other programs.
- **In Design Studio's own AI tab**, with your own key for Claude, or a model that runs on this
  computer (Ollama, LM Studio and others with an OpenAI-style address).

## Connect an AI app

1. The first time Design Studio finds an AI app on the computer it offers to connect it: press **Connect**.
   Later, the same is under *AI tab > Other apps > Connect Claude, ChatGPT...*, *Tools > Connect AI apps...*
   or the command `ConnectAI` (Rhino's name `MCPConnect` works too).
2. Close that app and open it again, once. For Claude on Windows, quit it from its icon beside the clock.
3. Ask it something like "what is in my Design Studio model?". An AI app has full access from the start: it can look, change,
   and open, save over and export files without asking, and **Connect** also turns off the AI app's own question at each step
   where that app has a setting for it (see below). To be asked instead, turn off *AI tab > Other apps > Full access without
   asking*; then Design Studio asks whether the app may (**Look and change** or **Only look**).

From then on it connects by itself, whichever of the two is opened first. There is no port to choose.

The window knows Claude, Claude Code, ChatGPT, Cursor, VS Code (Copilot), Gemini CLI and LM Studio, and
shows those that are on the computer. **Connect** adds Design Studio to that app's own settings file and keeps a copy of the file as it was
(`.before-design-studio`); **Disconnect** takes it out again. A file that Design Studio cannot write back whole, such as
one with comments in it, is left alone, and the window says so. If Design Studio is later moved to another
folder, it puts the entry right the next time it starts.

- **ChatGPT**: the ChatGPT app for the desktop and Codex, which share one settings file. ChatGPT in a
  browser cannot reach programs on your computer, and neither can Claude in a browser.
- **Claude, as an extension**: double-clicking *Design Studio for Claude.mcpb* in Design Studio's folder and pressing
  Install does the same, with a setting for the folders of headless work (below).
- **By typing**: `design-studio-mcp --apps` lists the apps, `design-studio-mcp --connect claude-code` (or `all`) connects,
  `--disconnect` undoes it. `--setup <app>` only prints what to add.
- **Any other AI app** needs `design-studio-mcp` as a local (stdio) MCP server, without arguments.

## Several files and several AI chats

Open as many files as you like, in tabs of the 2D screen or in several Design Studio windows (*File > New
window*, or open a second file from the folder). Up to eight windows can be reached.

- Each AI chat keeps to the file it began in, also while you look at another one. Two or more can work at the same time,
  each in its own file; your screen, selection and views stay as they are.
- A chat begins in the window you used last. Name another file ("in Kitchen.3dm, ...") and it goes there.
- *AI tab > Other apps* shows which chat works in which file, and the *Window* menu lists the files that are open.
- One answer to "may it connect?" counts in every window.
- Two chats in the same file take turns, script by script; each script is one step. Files in one window also take turns, so a long
  script in one makes the next wait; files in windows of their own, and headless slots, really run side by side.
- A command you are half way through does not stop a chat in another file. A chat in the file you are drawing in waits until
  the command is done.
- A file that another program or chat changed on the disk is not saved over by a chat that opened it before.
- When a chat's file is closed, it is told so; it does not go on in another file by itself.
- Each chat can take back only its own changes.
- Claude's own app runs one connection for all its chats. When those work in different files, each
  change has to say which file it is for, and Design Studio refuses one that does not.

## Use the AI tab

*AI tab > Settings*: choose Claude and paste a key from the Claude Console, or choose a model on
this computer and its address. Then ask in **Ask**. **Stop** ends an answer at once.

The tab also opens with `AiAssistant` (or `AI`) on the command line, and on the Structural screen
from *Manage > AI assistant*. An empty talk offers three things to ask for, by the screen. Beside
the box it says what is picked ("this"), with an **x** to unpick. A click on a "did" line picks
what was made or changed; **Undo this** takes the last one back. **Ask AI about this** is on the
right-click menu of a pick, in a joint dialog that has a note, and on a row of the drawing list:
it fills the box, and you send it.
A Claude key is billed by use to its owner's Console account; it is separate from a Claude plan.

## What an AI can do

Design Studio gives an AI three tools, so that they take little of what it can keep in mind:

| Tool | What it does |
|---|---|
| `get_model` | What is open: objects, layers, selection, levels, pages, the 2D drawing |
| `run_script` | Runs a short script: any 3D, 2D, BIM, layout, material or node-graph work, many steps in one go |
| `see_view` | A picture of any 3D view, of a page, of the 2D drawing or a part of it, of the sketch, or of a BIM plan (`bim:` and the floor's or view's name) |

It looks commands up from inside a script with `find('words')` when it needs them. docs/CLI.md
describes the scripts; the same ones run without a window with `design-studio-cli`.

Apps that show MCP prompts also offer five ready commands: *Model a steel frame*, *Connect and
check the steel*, *Make shop drawings and cutting files*, *Explain what is selected* and *Tidy
this drawing*.

Nearly every toolbar tool can be run from a script. Those that cannot are about your window
(layout, rendering to a window, sculpting brushes, picking with the mouse) or open a panel whose
work has commands of its own; `tests/test_ai_coverage.cpp` lists each with the reason.

## While you sculpt

Nothing has to be left for an AI to work. A call waits for the stroke under way, no longer. What you have sculpted so far
is put into the model first, so the AI sees, measures and changes the mesh as it is; `get_model` tells it which mesh has
the brushes. What it does to that mesh is there under the brush at once: where it only moves points (move, scale, bend),
levels, mask, polygroups and layers stay; where it makes new faces, the levels become one mesh, and mask and polygroups
are taken over from the old one. Undo in the sculpt goes back through your strokes and its steps in turn. Scripts have the
whole-mesh tools (`cad.DynaMesh`, `cad.ZRemesher`, `cad.DecimationMaster`, `cad.DeformMesh` and so on) and the brushes, by the
places a stroke goes along (`cad.SculptStroke`).

## The Sketch screen

`sketch.*` in a script draws on the Sketch screen and reads what is drawn there: lines, rectangles, circles, arcs, freehand,
text, dimensions, fills, layers, the scale and the paper. Lengths are in mm at the sketch's scale, y up.

- `sketch.toDraft()` draws the sketch, or a part of it, as exact 2D objects in the open file; hand-drawn shapes are made tidy.
- `sketch.over('top')` or `sketch.over('draft', {window})` puts a picture of the model or drawing under the sketch, to draw on.
- `screen('2d' | '3d' | 'bim' | 'sketch')` brings a screen up; nothing else changes what you look at.
- A script is one step there too: one Undo takes it back, and one that fails leaves the sketch as it was.
- The sketch belongs to the window, not to a file, so chats in several files of one window share it.
- It needs the window, and the Sketch screen inside it, which is on Windows only for now.

## The BIM model

The same three tools cover the BIM screen's model (Lapin, docs/LAPIN.md); there is no second server to
connect. It needs the BIM add-on installed.

- `get_model` gives its storeys, element counts and types.
- In a script, `bim.architecture.addWall({x1:0, y1:0, x2:5, y2:0})` runs any command of Lapin;
  `bim.model()`, `bim.objects({class, storey, name})`, `bim.query(name, args)` and `bim.quantities(id)` read it.
  `find('bim add door')` gives names and arguments. **Lengths in `bim.*` are metres**, as Lapin's are;
  the rest of a script stays in mm.
- One script is still one undo step, and a script that fails leaves the model as it was. The AI's own
  undo takes back both; the person's Undo takes back what shows in 3D and 2D, not the model itself.
- While the BIM screen is open on the file, the change shows there. Otherwise, and in headless slots and
  `design-studio-cli`, Lapin's engine runs without a window and ends with the program that started it.
- As with a guest in Lapin, an AI cannot pass file paths, reach the network or run Lapin's scripts through
  `bim.*`. Files go through `open()`, `save()` and `exportTo()`, which ask.
- `exportTo('house.ifc')` writes Lapin's IFC when the file holds a BIM model and no BIM objects of Design Studio's
  own; `{from:'bim'}` asks for it in any case.

## Structural steel

In scripts `steel.*` does what the Structural screen does: grids, members, plates, bolts, welds,
cuts, numbered connections and their saved settings, assemblies, numbering, drawings, reports and
cutting files, in millimetres. `find('steel')` lists the families and `find('steel cut')`, or a
component's number, gives the calls and fields. `get_model` says the grid, members, components,
what needs checking and the drawings, and what is picked in words. `see_view` shows a drawing
(`drawing:B/1`), one joint (`joint:#57`), an assembly (`assembly:B/1`), a grid line's elevation
(`elevation:A`) or a level's plan (`plan:4000`), also without a graphics card; `marks: true`
writes part marks on a 3D picture. A folder of cutting files or drawings is one question.
Joints are sized by rules of thumb and nothing is design-checked: an engineer must check them.
See docs/STRUCTURAL.md.

## Without the window: headless slots

An AI app can also work on files that are not on the screen. `open_slot` opens a file, or an empty
model, in a slot with no window; `get_model`, `run_script` and `see_view` take the slot's number;
`close_slot` closes it, saving first when asked. Up to eight slots work at once, each in a program
of its own, so a batch or a set of variations does not disturb what you are doing, and a crash in
one leaves the rest. `start_window` opens Design Studio when it is not open.

While full access is on, a slot may use any file on this computer, as the window lets the AI app do. With full access off, or for
an app you once answered **Only look** or **Don't allow**, it reads and writes files only in the folders you choose:
*Tools > Connect AI apps... > Choose a folder*. That counts from the next slot on, with nothing to restart. To hold an app
to certain folders in any case, name them:

```sh
claude mcp add --scope user design-studio -- "C:\path\to\Design Studio\bin\design-studio-mcp.exe" --files "D:\Jobs"
```

The Claude extension has a setting for them too. A file that is open in a window is worked on there, not in a slot. `--read-only` lets slots only look, `--slots 0` turns them off.

## What keeps it safe

- The connection stays on this computer and belongs to your Windows account. There is no
  network port, so no web page or other computer can reach it.
- **Full access without asking** (*AI tab > Other apps*) is on by default, for other AI apps and the AI panel. An app you
  once answered **Only look** or **Don't allow** keeps that answer. With it off, each program asks once before it connects;
  the same tab lists the ones you allowed and takes a permission back.
- **What full access means**: any AI app you connect on this computer can open, change, save over and export your files without a
  question first. It cannot delete files. Turn it off, or answer **Only look**, for an app you do not trust that far.
- **Work in Design Studio without asking me at each step** (*Tools > Connect AI apps...*, ticked by **Connect** while full access is on) writes the AI app's own setting that lets it use
  Design Studio's tools without its question at each call: Claude Code, Codex and Gemini. It covers these tools only, and goes when
  you untick it or disconnect. Apps connected before are offered it once, in the corner. The Claude app keeps its own question,
  where you can choose Always allow; Cursor, VS Code and LM Studio keep theirs, in their own settings.
- A script can do only what Design Studio's commands do. It cannot reach the network, other programs or your
  files, and it is stopped after 20 seconds (the time BIM takes to start is not counted).
- **Only look** means that: a script that would change something is taken back and refused,
  layers, pages, materials, numbering and drawings included.
- Every script is one **Undo**. If one line fails, the whole script is dropped. A script that worked on
  both sides is one Undo on the 3D screen and one on the 2D screen; the AI's own undo takes back both.
- Scripts can also read and write plain text files (`readText`, `writeText`: csv, tsv, txt, json, xml, svg, md), never programs
  or scripts. With full access off, opening, saving, exporting and saving over a file asks in Design Studio every time; the new files of one
  script are one question. Nothing deletes a file, and network folders are refused. A file an AI opens
  gets a tab of its own.
- LISP, Python scripts and Python nodes cannot be run or changed from here.
- Names and texts in a model are passed on marked as data, so that a note in a file
  somebody sent you is not taken for an order. An AI can still be fooled; the questions above
  do not depend on it.
- The key is kept in Windows Credential Manager, never in a model, a settings file or a log. On
  Linux and macOS it is kept only until Design Studio closes.
- What the AI reads from the model goes to the AI service you use. A model on this computer
  sends it nowhere.

## Not yet

- The Claude extension is made for Windows only; **Connect** works everywhere.
- 3D pictures leave out dimension and note text, which the window draws on top.
- Models have to accept tools to be of use in the AI tab; small ones on this computer often do not.

## For developers

```
AI app -> design-studio-mcp ----> named pipe or Unix socket -> Desk -> Gate -> ToolBox -> document
                  \------> design-studio-cli serve (one per slot) -------------> ToolBox -> a file, no window
design-studio-cli --live ------> the same
AI tab (Chat) ------------------------------------------> Desk
design-studio-cli ----------------------------------------------------> ToolBox -> a file, no window
```

- `ai/` holds it all: `pipe` (the local connection, reusable by any helper), `mcp` (the protocol),
  `tool_list`, `toolbox*` (what the tools do), `js` (the script engine, QuickJS), `flat` (pictures of
  drawings and pages without a graphics card), `headless` (a file without a window), `gate` (who may do what), `desk` (one call at a time, on the window's own
  thread, waiting while a command is being typed), `chat`, `http`, `secrets`, and for work without a
  window `slots`, `serve`, `batch` and `child` (starting other programs).
- Every word in `tool_list.cpp` is sent with every conversation. Put help where `find()` shows it instead.
- `app/src/ai_screen.*` is the tab and the questions, `ai_connect.cpp` the window that connects apps.
- `connect` finds the AI apps and edits their settings. `windows` runs in `design-studio-mcp`: it finds the open windows, keeps
  each connection to its file and routes a call that names one. A window works in a file behind the one on the screen with
  `App::withProject`, which puts the person's file back before the next picture is drawn.
- `tools/try_mcp.py` drives `design-studio-mcp` as an AI app would, with no AI service. `tools/check_ai.py <bin>` starts the app and
  works in every mode and in several files with three AI apps at once; `ai-check.yml` runs it on Windows for `feature/ai-*` branches.
- `design-studio-mcp` answers both the 2026-07-28 protocol and the older ones that start with `initialize`.
- Windows builds make `Design Studio for Claude.mcpb` beside the program (`mcp/CMakeLists.txt`).
- The Sketch page's side is `app/sketch/js/ai.js`, reached through `SketchScreen::ask` (WebView2 on Windows).
- Tests: `tests/test_ai*.cpp`, and `tests/sketch_ai.test.mjs` for the Sketch page (node, no browser).
