# Akriti without a window

`akriti-cli` does what Akriti does, from a terminal or from another program: it makes and
changes models and drawings, converts files, prints pages and takes pictures. No window opens
and nobody has to answer a question. It suits work in batches, checks that run by themselves and
AI coding agents, which write a script, run it, read the error and run it again.

On Windows it is in Akriti's `bin` folder: `akriti-cli.exe`.

```sh
akriti-cli script house.js -o house.akr -o house.ifc -o house.png   # run a script, write what it made
akriti-cli script fix.js -i old.dwg -o new.dwg                      # change a file
akriti-cli eval "cad.Box([0,0,0],[600,300],18).volume"              # one line
akriti-cli convert plan.dwg plan.akr                                # any format to any other
akriti-cli see house.akr plan.png draft                             # a picture: perspective, top ..., draft, page:NAME
akriti-cli model house.akr                                          # what is in a file, as JSON
akriti-cli help fillet edge                                         # commands by words, with their arguments
akriti-cli help                                                     # what a script can use
```

- `-i` and `-o` can be given more than once. The ending says the format. Reads akr, dwg, dxf, akd,
  3dm, step, iges, stl, obj, ply. Writes the same and ifc, pdf, svg, png.
- What a script prints and returns goes to standard output, what was made to standard error:
  `made #1-3 d1` means the 3D objects 1 to 3 and the 2D object 1. `--json` gives all of it on one line.
- An error names the line of the script, what was wrong and the arguments the command takes. The
  exit code is then 1 and nothing is written with `-o`.
- Words after `--` are in the list `args`.
- `--live` with `script`, `eval`, `model` and `see` works in the Akriti window that is open instead.
  Akriti then asks the person first, as it does for any AI app (docs/AI.md).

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
| `selected()`, `select(list)`, `layer(name, {...})`, `draft.layer(name, {...})`, `draft.space(layout)`, `plane('front')` | The selection, layers, the 2D layout and the working plane |
| `model()`, `graph()`, `graph.edit([...])` | A summary of the file; the node graph |
| `open(path)`, `save(path)`, `exportTo(path, {objects, from})` | Files |
| `picture(path, {view, ids, style, width, height})`, `readText`, `writeText`, `args` | Only on the command line |

Lengths are in mm. A script is one step: when it fails, nothing of it stays. Objects are written `#5`
in 3D and `d5` in 2D; a line drawn on one side is there on the other.

`examples/house.js` and `examples/variants.js` are whole scripts to start from.

## The other commands

`run file.txt` and `exec "Box 0,0 10,10 10"` run typed 3D commands. `script file.py` runs a Python script
where Akriti was built with Python, which the Windows downloads are not. `snapshot` and `render` make
pictures of the model.

## Limits

- DWG needs `akriti-dwg` beside the program, as in the window. Without it a DXF is written from the
  model's curves only.
- Commands that open a window, wait for a mouse drag or run LISP and Python are refused in a script.
- Without a graphics card, 3D pictures are made by following light, which takes longer.
