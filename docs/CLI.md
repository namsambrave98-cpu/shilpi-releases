# Design Studio without a window

`design-studio-cli` does what Design Studio does, from a terminal or from another program: it makes and
changes models and drawings, converts files, prints pages and takes pictures. No window opens
and nobody has to answer a question. It suits work in batches, checks that run by themselves and
AI coding agents, which write a script, run it, read the error and run it again.

On Windows it is in Design Studio's `bin` folder: `design-studio-cli.exe`.

```sh
design-studio-cli script house.js -o house.akr -o house.ifc -o house.png   # run a script, write what it made
design-studio-cli script fix.js -i old.dwg -o new.dwg                      # change a file
design-studio-cli draft "line 0,0 100,0 100,50" "circle 50,50 10" -o a.dwg  # 2D command lines as they are typed
design-studio-cli eval "cad.Box([0,0,0],[600,300],18).volume"              # one line
design-studio-cli convert plan.dwg plan.akr                                # any format to any other
design-studio-cli see house.akr plan.png draft                             # a picture: perspective, top ..., draft, page:NAME
design-studio-cli model house.akr                                          # what is in a file, as JSON
design-studio-cli help fillet edge                                         # commands by words, with their arguments
design-studio-cli help                                                     # what a script can use
```

- `-i` and `-o` can be given more than once. The ending says the format. Reads akr, dwg, dxf, akd,
  3dm, step, iges, stl, obj, ply. Writes the same and ifc, pdf, svg, png.
- `-o` does not write over the file from `-i` unless `--in-place` is given; the old one then stays beside it as `.bak`.
- What a script prints and returns goes to standard output, what was made to standard error:
  `made #1-3 d1` means the 3D objects 1 to 3 and the 2D object 1. `--json` gives all of it on one line.
- An error names the line of the script, what was wrong and the arguments the command takes. The
  exit code is then 1 and nothing is written with `-o`.
- Words after `--` are in the list `args`.
- `--live` with `script`, `eval`, `model` and `see` works in the Design Studio window that is open instead.
  With full access turned off Design Studio asks the person first, as it does for any AI app (docs/AI.md).

## Steel

```sh
design-studio-cli steel check model.akr [--json]                 # exit code 1 when something needs a look
design-studio-cli steel number model.akr --in-place              # or -o other.akr
design-studio-cli steel drawings model.akr --out dir [--types W,A,J,G] [--to pdf|dxf|svg|png]
design-studio-cli steel nc model.akr --out dir                   # DSTV .nc1, one per part mark
design-studio-cli steel dxf model.akr --out dir                  # plate outlines
design-studio-cli steel report model.akr bolt [--to csv] [--out file]
design-studio-cli steel components "end plate"                   # steel component 144
```

Everything else about steel is a `steel.*` call in a script (`design-studio-cli help steel`, or
`find('steel')` inside one).

The model is written only with `-o` or `--in-place`. A folder that already has files, or a report
file that is there, is left alone unless `--overwrite` is given. See docs/STRUCTURAL.md.

## BIM

With the BIM add-on installed, scripts have `bim.*` (docs/AI.md, The BIM model), lengths in metres:

```sh
design-studio-cli eval "bim.architecture.addWall({x1:0,y1:0,x2:5,y2:0})" -o house.ish
design-studio-cli model house.ish                       # storeys, elements, types
design-studio-cli eval "exportTo('house.ifc')" -i house.ish
```

`SHILPI_BIM` can name a folder that holds Lapin's engine.

## Many files at once

```sh
design-studio-cli batch purge.js jobs/*.3dm --out done/                # the same files, changed, in another folder
design-studio-cli batch plot.js  jobs/*.dwg --to pdf --jobs 8          # a PDF beside each drawing
design-studio-cli batch audit.js jobs/*.3dm --json > audit.json        # nothing written: only what the script returns
```

- Each file is worked on by a program of its own, four at a time (`--jobs`). One that crashes does
  not take the others with it.
- `--dry-run` says which file would become which, and runs nothing. Try one file before a hundred.
- No result replaces a file that is there unless `--overwrite` is given.
- After a failure no new file is started; `--keep-going` does them all and reports at the end. The
  exit code is 1 when any file failed or was not run.
- A script can still write where it likes with `save(path)` and `exportTo(path)`.

## Stay open: `serve`

`design-studio-cli serve` stays on one file and takes a tool call per line on standard input, so that a
program does not open the file again for every step:

```json
{"type":"call","id":1,"tool":"run_script","args":{"code":"open('C:/jobs/a.akr'); cad.Box([0,0,0],[10,10],5); save()"}}
{"type":"call","id":2,"tool":"get_model","args":{}}
```

Each answer is a line `{"id":1,"result":{"content":[...],"isError":false}}`. The tools are
`get_model`, `run_script` and `see_view` (docs/AI.md). It reads and writes files only in the
folders given with `--files`, or anywhere on the computer with `--all-files`; `--read-only` lets scripts only look, and `--seconds` is the longest
one script may take (120).

## Scripts

A script is JavaScript. The same script runs here, from an AI app and in the AI tab.

```js
const shelf = cad.Box([0,0,0], [600,300], 18)                      // any 3D, BIM, layout or material command
cad.FilletEdge(shelf.edges.slice(0,4), 3)
shelf.name = 'Shelf'; shelf.layer = 'Wood'
draft.CIRCLE([300,150], 40)                                        // any 2D command
graph.edit([{op:'add', type:'Box', inputs:{'x size':600}}])        // the node graph
objects({layer:'Wood'}).map(o => [o.name, o.volume])               // the last value is the answer
```

| Name | What it is |
|---|---|
| `cad.NAME(...)` | A 3D, BIM, layout or material command, by the name it has in the command line. One argument for each thing it asks: a point `[x,y,z]`, number, text, object or list. `null` presses Enter. A last `{Option: value}` sets options |
| `draft.NAME(...)` | A 2D command, answered the same way |
| `find('words')`, `nodes('words')` | Commands and their arguments; node types and their ports |
| `objects({layer, kind, name, ifc, visible})`, `draft.objects({type, layer, text, block})` | Objects, or a function that picks them |
| `o.kind layer name color box center volume area length faces edges normal text ifc level info` | What an object is. `layer`, `name`, `color` and `text` can be set |
| `draft.objects({in: [[x,y],[x,y]], crossing: true})` | What lies in a window, wholly or also partly. `text` also looks in the attributes of blocks |
| `draft.type('line 0,0 100,0')` | Command lines as they are typed; a space is Enter. Gives `{made, said}`, `said` with each question and its answer |
| `draft.shapes(list)` | For each outline: closed, length, area, direction, where it crosses itself, points given twice |
| `draft.loops(list, {gap})` | Closed outlines made of loose lines and arcs, chains that stay open, the gaps between loose ends, and places where more than two meet. `gap` joins ends that far apart |
| `draft.unused()` | Layers, blocks, styles and line types that nothing uses |
| `selected()`, `select(list)`, `layer(name, {...})`, `draft.layer(name, {...})`, `draft.space(layout)`, `plane('front')` | The selection, layers, the 2D layout and the working plane |
| `model()`, `graph()`, `graph.edit([...])` | A summary of the file; the node graph |
| `open(path, {import})`, `save(path)`, `exportTo(path, {objects, from})` | Files |
| `readText(path)`, `writeText(path, text)` | Plain text files. From an AI app: csv, tsv, txt, json, xml, svg and md |
| `sketch.*`, `screen(name)` | The Sketch screen, and which screen shows. Only in the window (`--live`); `find('sketch')` lists the calls |
| `picture(path, {view, ids, window, style, width, height})`, `args` | Only on the command line |

Lengths are in mm. A script is one step: when it fails, nothing of it stays. Objects are written `#5`
in 3D and `d5` in 2D; a line drawn on one side is there on the other.

Before a drawing goes to the laser:

```js
const l = draft.loops({layer: 'CUT'})
print(l.closed.length + ' outlines, ' + l.open.length + ' open', l.gaps)
draft.shapes({layer: 'CUT'}).filter(s => s.crosses_itself || s.double_points)
```

`examples/house.js` and `examples/variants.js` are whole scripts to start from.

## The other commands

`run file.txt` and `exec "Box 0,0 10,10 10"` run typed 3D commands. `script file.py` runs a Python script
where Design Studio was built with Python, which the Windows downloads are not. `snapshot` and `render` make
pictures of the model.

## Limits

- DWG needs `design-studio-dwg` beside the program, as in the window. Without it a DXF is written from the
  model's curves only.
- Commands that open a window, wait for a mouse drag or run LISP and Python are refused in a script.
- Without a graphics card, 3D pictures are made by following light, which takes longer.
