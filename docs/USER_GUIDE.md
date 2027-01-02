# Using Design Studio

Design Studio was called Shilpi before, and Akriti before that. Files, settings, shortcuts and saved keys carry over, so the settings
folder and a few names inside files still say Akriti.

## The screen

- **Persona tabs**: *Draft 2D*, *Model 3D*, *BIM*. Model 3D and BIM share one
  document. Draft 2D has a screen and drawings of its own, described under
  [Draft 2D](#draft-2d); the rest of this list is about the other two.
- **Tool palette** (left): the persona's commands. Hover for help.
- **Viewports** (centre): Top, Front, Right and Perspective. Click a view's
  name for its menu (change view, zoom extents, maximise, shaded, x-ray).
- **Side panels** (right): two, one above the other, with their tabs as icons
  down the right edge. *Layers*, *Materials*, *Scenes* and *Display* start in the
  upper one, *Properties*, *Sheets*, *Python* and *AI* in the lower one. Drag an
  icon to another place or to the other panel, drag the line between them, and
  use + for more and the gear to move, close or put them back. The Window menu
  shows and hides them.
- **Command line** (bottom): type commands and values here.
- **Status bar**: cursor coordinates, snap toggles, units, current layer.
  *Osnap* turns every object snap on or off; the single snaps (End, Mid,
  Cen, Near, Point) only work while it is on. Snap points hidden behind a
  shaded surface are skipped. *Filter* opens the selection filter. These
  settings are kept for the next session.

## Properties

The Properties panel is a row of pages, shown as icons at its top. Which pages there are follows what is picked,
and the panel stays on the page you chose.

- **Object:** name, layer, display colour and display mode, draw order, group, shadows in Rendered views and
  Render, isocurves and their density, linetype and printing, section style, curve arrowheads and the size,
  volume and area. **Match...** takes these from another object; **Details...** lists everything about one.
- **Material** and **Texture mapping:** for surfaces, solids and meshes. The material's preview and main settings
  are on the page itself. Ctrl+Shift+click picks one face, which can have a material of its own.
- **Text**, **Dimension**, **Hatch**, **Light**, **Detail**, **Clipping plane** and **Block** appear when something
  of that kind is picked. A block's copy can be moved, turned, resized or swapped for another block there.
- **User text**, and **BIM** on the BIM screen.
- With nothing picked: **View** (title, projection, display, camera and target, picture behind the view),
  **Layout** when a layout is open, and **File**.

With several objects picked, a setting on which they differ says *varies*; changing it gives all of them the new
value.

## Selecting

Click an object to select it. Drag a box from left to right for a **window**
(only objects wholly inside are picked) or from right to left for a
**crossing** (anything the box touches, hidden or not). A drag that starts on
an object moves it, as in Rhino; hold Alt before you press to draw a box from
there, or choose *Only picked objects move* under Options, Mouse.
Tap or hold Alt while dragging to leave a copy. When several objects lie under
a click, a small list asks which one, and shows each as you point at it. The **selection
filter** (*Filter* in the status bar) sets which kinds can be picked: points,
curves, surfaces, polysurfaces and solids, meshes, annotations, and for
commands that take them, edges and faces. While a kind is filtered out it
cannot be picked by clicking or by a box, and the button turns orange.

**Groups**: `Group` ties objects together so a click on one picks them all;
`Ungroup`, `AddToGroup`, `RemoveFromGroup`, `SetGroupName` and `SelGroup` look
after them. Groups are kept in Design Studio files and in .3dm files. The Properties
panel shows the group of what is selected.

**Hiding and locking** (the *Visibility* tools): `Hide` (Ctrl+H) takes objects
out of view and `Show` (Ctrl+Alt+H) brings them all back; `ShowSelected` draws
the hidden ones see-through so you can pick the ones to bring back. `Lock`
(Ctrl+L) keeps objects in view, greyed, so you can snap to them but not pick
or change them; `Unlock` (Ctrl+Alt+L) and `UnlockSelected` free them. A
locked layer locks its objects the same way. `Isolate` hides everything but
the chosen objects and `Unisolate` brings back what it hid; `IsolateLock` and
`UnisolateLock` do the same with locking. `HideSwap` and `LockSwap` swap the
two sides. Hidden and locked objects keep that state in Design Studio and .3dm files.

**Holes** (the *Holes* tools): `RoundHole` drills a round hole where you click
on a surface, through or to a depth. `MakeHole` cuts flat closed curves in,
square to their plane; `PlaceHole` sets a closed curve onto a surface by a base
point; `RevolvedHole` spins a profile round its axis into a drill shape (a
countersink, say) and sinks it in. To change a hole that is already there,
click an edge round its rim: `MoveHole` closes it and opens it elsewhere,
`CopyHole`, `MirrorHole`, `ArrayHole` and `ArrayHolePolar` add copies, and
`RotateHole` turns it round a point. While a command asks for a point on the
object, the cursor rides on its surface. `UntrimHoles` removes the holes from
a surface.

**History**: turn on *Record history* in the Edit menu (or type `History`).
Objects made from other objects while it is on remember how: move a curve, or
drag its control points, and a loft, extrusion, offset or array made from it
is made again to follow. A chain follows along. Changing an output by itself
(moving it, say) or deleting one of its inputs makes it stop following.
`HistoryUpdate` remakes everything now, `HistoryPurge` makes objects forget,
and `SelChildren` and `SelParents` select what was made from the selection, or
what it was made from. History is kept in Design Studio files.

### Picking with a shape

Hold the left button and drag after starting one of these; they also answer a command that is asking for objects.

- `SelWindow`, `SelCrossing`, `SelRectangular`, `SelCircular`: a rectangle or a circle, taking what is inside or what it touches.
- `Lasso`: draw round things. `SelFence`: draw a line across them. `SelBrush`: paint over them.
- Hold Ctrl while you let go to take objects off the selection.
- `NamedSelections` keeps a selection under a name, in the file.

## Views

`SetObjectDisplayMode` shows single objects as a wireframe, ghosted, shaded or rendered in every view. `Picture` lays a PNG or JPG in the model to draw over.

Typed view commands act on the active view (the one with the orange name).
`Zoom` takes Extents, All, Selected, In, Out, Factor or Target; `ZoomNaked`
frames the open edges of the selection. `Pan` and `RotateView` take Left,
Right, Up or Down. `SetView` picks Top, Bottom, Left, Right, Front, Back or
Perspective; `Plan` looks straight down on the construction plane;
`Isometric` (SW, SE, NE or NW) and `Parallel` draw without perspective, and
`Perspective` brings it back. Every orbit, pan, zoom and view change can be
stepped back with `UndoView` and forward with `RedoView`. `NamedView Save
<name>` keeps a view in the file; `Restore`, `Delete` and `List` look after
them. `LockViewport` stops a view from moving. `ShowDir` draws curve
directions and surface normals, `ShowEnds` marks where curves end.
`ViewCaptureToFile [path] [factor]` saves a PNG of the active view (factor 2
for twice the size); with no path it goes to your Pictures folder. Most of
these are also in the *View* menu, which can hide the tool palette and the
side panel too.

**Clipping planes**: `ClippingPlane` draws a rectangle on the construction
plane that hides everything on the side you drew it from, so you can see
inside a model. Move or rotate it like any curve; `Flip` turns it round;
`ClippingSections` draws the curves where it cuts the objects. Up to eight
cut a view at once. See *Clipping planes* below for views, objects and depth.

On a computer with slow graphics a view is drawn with fewer dots while it turns or slides, so that
it follows your hand, and sharp again as soon as it stands still. Views that do not change are not
drawn again at all. The size, area and volume of an object with many faces are worked out when you
press the button for it in Properties, so that a click on a big object never makes you wait.

### Scenes

A scene keeps how the model looks now under a name, as in SketchUp: where the view looks from, which objects are hidden, which layers are on, what the clipping planes cut, the display mode, the sun and the construction plane.

- **Make one:** set up the view, open the *Scenes* panel on the right and press **+**. Type a name, or keep *Scene 1*.
- **Go to one:** click it. The view glides there, and Undo takes back what it changed in the model.
- **Change one:** set the view up again and press the round arrow (Update).
- **Name and order:** double-click a scene to rename it, drag it up or down, right-click for the rest.
- **What it brings back:** press the sliders button, then untick what a scene should leave alone, such as the layers.
- **Play:** shows them one after another; Esc stops. Under the sliders button you set how long the way takes and how long each stands. Right-click a scene to leave it out.

Named views, and the scenes of a SketchUp file, are listed there too, with their camera alone until you press Update. Typed: `Scene Save|Update|Restore|Next|Previous|Play|Stop|Rename|Delete|List`. Scenes are kept in the file, a `.3dm` too, until another program saves it again.

### Edges and smooth forms

The *Display* panel has the edges of the display mode the view is in: their colour (one, or each object's), width, and which are shown.

- **Smooth edges:** where two faces run on into each other, as along a fillet.
- **Seams:** where a closed face, such as a cylinder's, meets itself.
- **Naked edges:** edges of one face only, the rim of a surface or a gap in what should be closed. *Own colour* makes gaps easy to find; edges with more than two faces are then orange.
- **Isocurves**, **Mesh wires:** lines along surfaces, and the edges inside meshes. Rendered starts without them.
- **Outline:** a line where a round form turns away from you.

Rendered draws round forms from finer meshes than Shaded, made while you work, so a form may get smoother a moment after it appears. *Smoothness* has *Very smooth* for close looks and *As in Shaded* for the lightest drawing. A Rendered view that stands still is evened out over the next few pictures.

### More views

Point at a view's title and open its menu, then **Viewport layout**: split the view, open a new one, close it, or take it into a window of its own. The same is in View > Viewport layout and as commands: SplitViewportVertical, SplitViewportHorizontal, NewViewport, NewFloatingViewport, ToggleFloatingViewport, CloseViewport, 3View and 4View (back to the usual four). Drag the border between views to size them. There can be ten.

WindowLayout keeps the panels and views under a name and brings them back. ViewportProperties shows the lens, the camera and what it looks at. WalkAbout walks with the arrow keys, Turntable keeps turning, TiltView turns the picture.

`BackgroundBitmap` puts a photo behind a view, and `PerspectiveMatch` turns the camera until the model lies on it: click six points of the model, each followed by its place in the photo.

### Guides and SmartTrack

- **AddGuide** draws an endless line by two points; the cursor snaps to guides and to where they cross. RemoveGuide takes one away, or all. They are kept in the file.
- **SmartTrack** (status bar): while a command asks for a point, rest on an end, point,
  middle, centre or vertex, or tap Ctrl anywhere, to remember it (tap twice to forget all).
  Lines then run from it at the Ortho angle and hold the cursor, also where two cross and
  where one meets a curve. On such a line, a typed distance counts from that point
  (Alt+Enter: from the last point) and `r x,y` is measured from it. Smart ortho, smart
  tangents, parallels and more are in Options > Modeling Aids. Alt hides tracking and guides.
- **NamedCPlane** keeps construction planes, **MPlane** ties one to an object so that it moves and turns with it, **AutoAlignCPlane** puts it on whatever you select.

### Places kept by name

NamedPosition keeps where objects are and puts them back there, however they were moved or turned. Snapshots keep positions, hidden and locked objects, layers, colours and materials together.

### Macros that wait

In Macros and command files, `Pause` waits for one answer and `MultiPause` until the command ends: `Circle Pause` on one line, `25` on the next.

## Push Pull mode

The *Push Pull* tab in Model 3D turns on a way of modelling like SketchUp's; leaving the tab gives the usual Design Studio
back. The left panel holds its tools. One key starts a tool with no Enter, and it stays until you pick another:

| Key | Tool | Key | Tool |
|---|---|---|---|
| Space | Select | P | Push/Pull (double-click repeats the last distance) |
| E | Eraser | F | Offset (double-click repeats) |
| B | Paint | M | Move |
| L | Line | Q | Rotate |
| R | Rectangle | S | Scale |
| C | Circle | T | Tape measure and guides |
| G | Polygon | O, H, Z | Orbit, pan, zoom |
| A | Arc | Shift+Z | Show everything |

Click to start and click to finish, or type a size and press Enter (also just after finishing, to correct it). Lines
that close a flat outline make a surface, a line drawn across a face splits it, closed faces make a solid, and erasing
an edge joins the faces beside it. The cursor snaps to ends, middles, edges and faces; the arrow keys lock a direction,
Shift holds the one you are on, and Esc cancels. The middle button orbits, with Shift it pans, and the wheel zooms at
the cursor. Everything drawn is ordinary Design Studio geometry and saves to `.3dm` as usual.

**Move** takes what is selected. With nothing selected it takes the face, edge or corner under the cursor, and what
joins it stretches to follow, so that dragging a ridge line up makes a roof.

**Select** takes a whole shape with one click. A double-click takes just the face with its edges (or an edge with the
faces beside it), which Move then stretches (or, with Ctrl, copies on its own) and Delete takes out; a third click takes everything joined to the shape.
To run a moulding round a face, double-click the face (or Alt+click it with Follow Me) and then click the small shape
standing across one of its edges.

**Scale** puts grips on the box round what is selected. Drag a corner to size it evenly, or an edge or face grip to
stretch it that way only; Shift swaps the two, Ctrl works from the middle, and a typed `2` or `2,1.5` sets the factor.

**Edges you don't want to see** can be left in place: with the Eraser, Shift+click hides an edge and Ctrl+click also
softens it, so that the faces shade smoothly across. Type `UnhideEdges` to draw them again.

**Ctrl**, tapped or held through the click, gives a tool its other way:

| Tool | With Ctrl |
|---|---|
| Push/Pull | Starts a new face: the old outline stays, to build storey on storey |
| Move, Rotate | Copies; then type `x5` for five in a row, or `/5` to share five over the distance or angle |
| Rectangle | Draws from the centre |
| Scale | Scales about the middle |
| Tape | Measures without placing a guide |
| Paint | Paints the whole object; Shift paints everything that looks the same |

With Select, Ctrl adds to the selection and Shift adds or takes away.

## Mouse

| Action | Effect |
|---|---|
| Left click | Pick a point for the running command, or select an object |
| Shift / Ctrl + click | Add to / remove from the selection |
| Left drag | Window selection (drag right) or crossing (drag left) |
| Right drag | Orbit (perspective) or pan (parallel views); Shift pans |
| Middle drag | Pan |
| Wheel | Zoom at the cursor |
| Right click | Enter: finish input, or repeat the last command |
| Middle click | Radial menu with the persona's eight main commands |
| Alt (held) | Turn snaps off while moving |

## Keyboard

| Key | Effect |
|---|---|
| Enter or Space | Finish input / repeat last command |
| Esc | Cancel the command, or clear the selection |
| Up / Down | Command history |
| Letters | A list of commands that match; click one, or choose with Up and Down and press Enter |
| Tab | Complete the command name; while a point is asked for, lock the direction |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+S, Ctrl+O, Ctrl+N | Save, open or import, new |
| Ctrl+E | Zoom extents in every view |
| Ctrl+H / Ctrl+Alt+H | Hide the selection / show everything hidden |
| Ctrl+L / Ctrl+Alt+L | Lock the selection / unlock everything |
| Delete | Delete the selection |
| F4 / F7 / F8 | Shaded on/off, grid on/off, ortho on/off |

### Your own keys and short names

The gear at the top right of every screen, or `Options`, opens the settings.

- **Keyboard**: press *Set a key...*, press the keys, type or pick a command, *Keep*. The 3D and drafting screens have their own keys.
- **Aliases**, short names for commands: `ze` runs `Zoom Extents`. Rhino's usual ones are there; add yours, with options if you like. The drafting screen keeps its own list.
- **From Rhino...**, on the Keyboard and Aliases pages, or `ImportRhinoShortcuts`: brings in your own shortcuts and aliases. With Rhino on the same computer it finds them by itself (Rhino's settings file holds only the keys you changed; Rhino's usual keys, Tab, Shift+Home and Ctrl+1 among them, are here from the start); from another computer, run `OptionsExport` there and pick that file, or the text file of Rhino's Options > Aliases > Export. A list shows what each will run, what it does now and which need a command that isn't here; untick what you don't want.
- **Toolbars**: see below.

### The ribbon, and how it looks

The tools stand in a ribbon with tabs: the ones used most are large with their name below, the others small with their name beside, in groups with a title. What a narrow window has no room for is under *7 more* or under the group's own button. The small triangle beside a tool opens its relatives, and what a right click on it does. The tools that make things are down the left side; drag its right edge to make it wider or narrower (narrow, the pictures stand alone), double-click the edge for the usual width. The drafting screen works the same way, with its Draw tools on the left and the properties on the right.

Under Options, Appearance:

- **Style of the icons**: six styles, for the 3D, BIM and drafting screens at once.
- **Look of the panels**: plain, or clear, frosted or fluted glass, which let the drawing show through. The glass looks give the graphics card more to do; on a slow computer choose *Plain*.
- **Movement**: icons grow under the mouse and tabs and screens glide. Untick it to have everything at once.
- **Toolbars**: *Classic toolbars, pictures alone* brings back the toolbars of before. Each layout keeps its own changes. *Ribbon with names* in the menu of a toolbar's gear changes it too.
- **Lines of history above the command box**: with the ribbon there are none, and the last message stands in the box itself. Drag the lower edge of the command box for more.

### Moving and changing toolbars

- Drag a tab along the strip to reorder it, off the strip to let it float, or to any side of the views to dock it there. Drop it on other tabs to join them. The dotted handle moves a whole group.
- Hold Shift and drag a button to move it, with Ctrl too for a copy.
- Right-click a tab, or click the small gear at the end of the strip, to hide and show toolbars, make a new one, change the size of the buttons or lock everything in place.
- With the *Toolbars* page of Options open, click a button to change what it does, its right click, its picture and the relatives behind its triangle. Drag commands from the list onto a toolbar, and drag buttons off to take them away.
- `ToolbarReset` puts everything back.

### The left side follows the tab

The tabs at the top mostly hold the tools that change things. The left side shows the ways of making them for the tab you picked: curves for *Curve*, surfaces (loft, sweeps, network, patch...) for *Surface*, and so on for solids, meshes, SubD, lights (*Render*), notes (*Annotate*) and BIM. In the classic toolbars these tabs are called *Curve Tools*, *Surface Tools* and so on. The other tabs keep the general tools there. Each set is a toolbar of its own (*Make Curves*, *Make Surfaces*...) that you can change like any other. To keep the general tools there all the time, right-click the dotted handle and untick *Left side follows the tab*.

## Typing points and values

- `10,20` or `10,20,5` — a point on the view's construction plane
- `@50,0` — 50 mm along x from the last point
- `@100<45` — 100 mm at 45° from the last point
- a number — a distance, radius, height or count when the prompt asks for one
- `#3` — object number 3; `all`, `last`, `sel` — object sets
- `enter` — finish a list (in scripts: `BooleanDifference #1 enter #2`)

## Options while a command runs

Options show as buttons beside the prompt, such as `Copy=No`. Click one to flip
it, pick from its list or run it, or type enough of its name to tell it apart:
`c` flips Copy, `Copy=Yes` sets it, `Spacing` asks for the value. Options that
do not fit are under *More*. Commands with many options (`BoxEdit`, `SetPt`)
open a window as well. A command remembers its options until Design Studio closes,
apart from Copy, which only stays after `RememberCopyOptions`.

## Move, scale, array and align

What a command will do is drawn in red in every view while you move the mouse,
with the factor, angle or count beside the cursor.

- **Move and copy**: `Move` (Vertical, Normal), `Copy` (as many copies as you
  like; InPlace, UseLastDistance, UseLastDirection), `Rotate`, `Rotate3D`, `Mirror`.
- **Scale**: `Scale` (all three directions), `Scale2D`, `Scale1D` (any direction; 0
  flattens), `ScaleNU` (three factors), `ScaleByPlane`, `ScalePositions` (moves
  objects apart without changing their size). Type a factor, or click two
  reference points. *Rigid=Yes* moves each object without changing its size.
- **Array**: `Array` (rows, columns and levels), `ArrayLinear`, `ArrayPolar`, `ArrayCrv`,
  `ArraySrf`, `ArrayCrvOnSrf`. Before Enter, change the numbers with the buttons.
- **Line up**: `Align`, `Distribute`, `SetPt`, `ProjectToCPlane`, `BoxEdit`.
- **Place on something**: `Orient`, `Orient3Pt`, `OrientOnSrf`, `OrientOnCrv`,
  `OrientCrvToEdge`, `RemapCPlane`, `Splop`.
- **Change shape**: `Shear`, `Stretch`, `SoftMove`, `Maelstrom`, and Bend, Twist, Taper and Flow.

Groups stay together, and copies of a group are a new group.

## Gumball and construction planes

Select objects and the gumball appears at their centre.

- **Arrow**: move along that axis. Ctrl+drag an arrow to extrude instead.
- **Arc**: rotate about the axis.
- **Square on the shaft**: scale along that axis; hold Shift to scale all three.
- **Dot past the arrow tip**: extrude curves into surfaces and surfaces into solids.
- **Quarter square between two axes**: move in that plane.
- **Centre square**: move freely on the construction plane.

A dot past an arrow tip extrudes; a square past it cuts solids with a selected flat
curve; the ball to one side opens the gumball menu (so does a right click on any handle).

| Do this | On | It does |
|---|---|---|
| Tap Alt while dragging, or hold it at the release | any handle | works on a copy |
| Ctrl-drag | arrow or plane square | extrudes |
| Ctrl-drag | rotation arc | a straight loft from where the curve was to where it is turned |
| Ctrl-drag | extrude dot | open extrusion |
| Ctrl-drag | cut square | adds a boss |
| Ctrl-drag | centre | moves the gumball alone |
| Shift-drag | scale square | all three axes |
| Shift-drag | plane square | scales in those two directions |
| Shift-drag | extrude dot or cut square | both ways |
| Click | a handle | type a value; Shift+Enter goes the other way. At a scale square, `2` is a factor, `10mm` a size, `+2mm` grows it |
| Type a number and Enter | while dragging | holds the distance, the angle step or the factor |
| Double-click and drag | a handle | moves (on an arc: turns) the gumball alone |

Drags follow grid snap and Ortho when they are on, and object snaps with *Snappy
dragging*. The menu has Reset, Auto reset, alignment (CPlane, object, world, view),
Smooth dragging, Drag strength and more; `GumballSettings` chooses which handles show and
their size. `GumballRelocate` places it by points; `GumballReset` puts it back. The
gumball also works on parts: pick faces, edges or corners with Ctrl+Shift+click, or points
after `PointsOn`. Each change is one undo step.

## Construction planes

Each view has its own construction plane, and typed coordinates are on it. `CPlane`
takes a new origin, or one of: `All` (every view), `Curve` (square to a curve),
`Elevation`, `Gumball`, `Object`, `Rotate`, `Surface`, `Through`, `View` (parallel to the
screen), `World` (Top, Bottom, Front, Back, Left, Right), `3Point` (with `Vertical` or
`ZAxis`), `Undo` and `Redo`. *View > Back to the view's own* drops it.

`AutoAlignCPlane` (the *Auto CPlane* pane) puts the plane on the flat curve, edge or
surface you select and takes it back afterwards: modes Object, World, View (Ctrl+R),
`Locked` (Ctrl+1) and `Sticky`. `NamedCPlane` keeps planes (Save, Restore, Rename,
Delete); `MPlane Attach` or `MPlane UseObjectPlane` ties one to an object.

## Exact points

- **Coordinates:** `x,y` or `x,y,z` on the construction plane; `w` in front for the world;
  `r` or `@` from the last point; `dist<angle`; `dist<angle<elevation`; `x,y<elevation`;
  `dist<N30dE` as a surveyor writes it. `40` holds a distance, `-5` steps of 5, `<30` an
  angle.
- **Formulas** work wherever a number does: `2m+5cm`, `10*sin(30degrees)`, `1-3/4`,
  `sqrt(2)*10`, `<pi/6radians`.
- **Point filters:** `.x`, `.y`, `.z`, `.xy`, `.xz`, `.yz` (`.wx` ... for the world) take those
  coordinates from the next pick.
- **One-time snaps,** typed at a point prompt or picked from the Osnap strip with Ctrl held:
  `NoSnap`, `From`, `Between`, `Along`, `AlongParallel`, `PerpFrom`, `TanFrom`, `OnCrv`,
  `OnSrf`, `OnPolysrf`, `OnMesh` (`POnCrv` and the like last until the command ends),
  `Percent`.

## Fillets, corners and edges

- `Fillet` and `Chamfer` take two curves near the corner they make; `Connect` only brings them to the corner. Radius, Join and Trim are options on the command line. Pick the same polyline twice to round one of its corners, or use `FilletCorners` for all of them.
- `Extend` takes a length, a point to reach, or objects to run into (`ToObjects=Yes`).
- `FilletEdge` and `ChamferEdge` ask for edges: click them, or click a whole solid for all of its edges. `EndRadius` makes the radius change along the edge.
- `Shell` leaves the faces you click open.
- `PushPull`, `Boss` and `Rib` add to a solid or cut it; `WireCut` cuts it with a curve.
- `VariableFilletSrf`, `VariableChamferSrf` and `VariableBlendSrf` join two crossing surfaces with a size that changes along the way.
- `Sketch` draws a curve freehand, on the surface it starts on or on the construction plane.

## Editing curves and surfaces as NURBS

Commands here change the control points and knots themselves; trims and holes stay, and nothing is refitted unless the text says so.

- **Points:** `PointsOn` (F10) shows control points, `EditPtOn` shows points on the curve itself. Click to pick, Shift adds, drag or use the gumball. `SelU`, `SelV` and `SelUV` pick whole rows, `NextU` and its relatives step along them. With points picked, `Weight`, `MoveUVN` and Delete work on them; on a surface, whole rows can be deleted.
- **Structure:** `InsertKnot`, `RemoveKnot`, `ChangeDegree` and `SrfSeam` or `CrvSeam` keep the shape (removing knots may change it a little). `InsertControlPoint` leaves the other points in place, so the shape changes a little. `MakePeriodic` makes closed shapes smooth all the way round.
- **Meeting smoothly:** `Match` and `GCon` for curves, `MatchSrf`, `BlendSrf` and `EdgeContinuity` for surfaces. The report gives gap, angle and curvature difference; G0 is position, G1 tangency, G2 curvature.
- **Shaping a blend:** after the two edges `BlendSrf` shows its shape curves with handles. Click a handle, then its new place; Enter makes the surface. `Symmetric` moves the other side too, `Turning` lets a handle swing sideways, and `Click to` adds or removes shape curves. `SameHeight` and `PlanarSections` work as in Rhino. The blend stays smooth at both edges whatever you do. With Record History on it follows when its inputs change.
- **Edges in several pieces:** `ChainEdges=Yes` in `MatchSrf` and `BlendSrf` takes every edge that carries on smoothly from the one you pick, also on other surfaces.
- **Matching both ways:** `Average=Yes` in `MatchSrf` changes both surfaces so they meet halfway. `ClosestPoints=Yes` fits a short edge onto part of a long one. `Isocurves` sets which way the isocurves cross the edge.
- **Look before Enter:** `Loft`, `Sweep1`, `Sweep2`, `Flow`, `FlowAlongSrf`, `Twist`, `Bend` and `OffsetSrf` draw the result and open a
  small window with their options. Change what you like, then press Enter or OK; Esc leaves everything as it was. If nothing can be made
  with those options, the window says why. On one line: `Loft #1 #2 #3 enter Style=Loose Closed=Yes`.
- **Loft styles:** Normal and Tight run through the curves (Tight hugs them where gaps are uneven), Uniform spaces them evenly, Loose
  takes their control points and stays smoother, Straight joins them with flat rulings. Closed comes back to the first curve; CapEnds fills flat ends.
- **`Sweep1`:** pick the rail, then one or more sections, each where it stands. Freeform turns with the rail, Roadlike keeps sections
  upright on the construction plane. Sharp corners of the rail are mitred.
- **`Flow`:** pick base and target near the ends that belong together. Lengths stay true; Stretch=Yes fits the whole base to the whole target.
- **From curves:** `Sweep2` keeps the rails exactly and uses the sections' own control points. `NetworkSrf` takes closed curves too, in one direction or both.
- **Mending:** `RemoveMicroEdges` takes out slivers and tiny edges that make `Check` say an object is not valid.
- **Joining:** `Join` joins edges within twice the tolerance and never moves the surfaces. `JoinEdge` closes wider gaps, `UnjoinEdge` opens a joined edge, `NonmanifoldMerge` lets more than two surfaces share one. `ShowEdges` marks naked edges in magenta and non-manifold ones in orange.

MoveEdge moves an edge of a solid and FoldFace turns faces about an axis; the faces around follow. SolidPtOn shows the corners of a solid as points to drag.

### Cages

CageEdit bends objects by a few points round them. Pick the objects, then a box, a line or a curve as control; drag its points (PointsOn shows them) and the objects follow. ReleaseFromCage lets go and keeps the shape; ExtractOriginalCaptives gives the shape from before.

## Blocks
- `Block` (Ctrl+B) keeps picked objects once, under a name, and puts one use of them in their place. `Insert` (Ctrl+I)
  puts more uses in the model, at any scale and turn, or brings in a whole file as a block. A linked file can be read
  again after it changes.
- Block attributes let each use say something of its own, like the number on a door. Type the text once,
  run `ConvertTextToBlockAttribute` on it (a name for the attribute, and what to ask for), then make the block.
  Each use keeps its words under User text in its properties. `AddMissingBlockAttributeKeys` gives older uses the
  attributes that the block's texts got later. Rhino's own attribute fields are read the same way.
- `BlockEdit` opens a block where it stands: change its parts, draw new ones, then press Save in the bar at the top of
  the view. Every use follows. Cancel leaves the block as it was.
- `BlockManager` lists the blocks with how often each is used, and renames, selects, edits and deletes them.
- Parts keep their own layers, colours and materials. A use can be moved, turned, scaled and mirrored, not bent or cut:
  `Explode` takes it apart one level, `ExplodeBlock` all the way down. Blocks go to and from .3dm files as blocks.

## Meshes
- `Mesh` makes a mesh from surfaces and solids; the Mesh menu and the Mesh Tools tab hold the shapes (box, sphere,
  cylinder, cone and more), the booleans, repair, welding, reducing and the tools that take faces apart. STL, OBJ and
  PLY files open as meshes, and meshes are kept in .akr and .3dm files.
- Hold Ctrl+Shift and click a mesh to pick one face, edge or corner. Delete removes the picked faces (or the faces
  around a picked edge or corner); the mesh commands use what is picked. Commands that ask for faces, edges or vertices
  take plain clicks, or names such as `#5.f12`, `#5.e3` and `#5.v7`.
- Vertex in the object snaps finds the corners of meshes. It shows only while the model holds a mesh.
- Most other commands take meshes too: moving and bending, Trim and Split, Section, Contour, Volume, Make2D, prints.
- `MeshToNURB` turns a mesh into surfaces, one for each flat patch. `MeshRepair` tells what is wrong with a mesh and
  mends what it can. Colours given to vertices or faces are kept in files but not drawn yet.

AutoSurface (the Wrap tab) turns a scan or sculpted mesh into surfaces that go to STEP. A dense scan, 50,000 triangles or
more, is covered with one net of four-sided patches that run smoothly into each other, fitted all at once; a closed mesh
becomes a solid. Sharp folds inside such a scan are rounded over; its open edges and their corners are kept. A crisp
line such as the one where a flat plinth meets the form comes out a little ragged in close-up. Where the surfaces
could not be brought back to the scan, the report says so and gives the place. Smaller
meshes get as few surfaces as say the same, with their sharp edges.

ShrinkWrap makes one closed mesh round anything, open or overlapping, for printing. ThicknessAnalysis colours where solids and closed meshes are thin; ThicknessAnalysisOff ends it.
- Going in and out of sculpting: pick a brush, or press the *Sculpt* tab, and you are in; Esc, *Leave* or any other tool
  and you are out. There is nothing to accept, the work is in the model. Going back in, the sculpt is as you left it: undo
  steps, levels, mask, polygroups, layers. They last until the file is closed; the file itself keeps the shape. A click on
  another mesh goes on with that one. *Discard* puts the mesh back as it was when you came in. AI apps can work meanwhile.
- Sculpting (`Sculpt`): *DynaMesh* makes the mesh again as even faces. *Keep sharp edges* leaves edges where they are,
  *Close holes* off leaves an open surface open, *Extra detail* adds smaller faces where fine detail needs them.
- Sculpting on levels: *Divide* (Ctrl+D) adds a finer level. Shift+D goes down to shape the large forms, D up again to
  the detail, which follows. *Keep the detail as levels* builds levels over a DynaMesh, ZRemesher or Decimate result.
- *Pen:* pressure sets how strong a stroke is, or also its size. *Pen softness* sets how light a touch is enough. If the
  pressure bar stays empty while you press, choose another *Pen driver* below it.
- *Alpha:* the one you pick is used by every brush, unless *One alpha for every brush* is off.
- *ZRemesher* makes new four-sided faces in rows that run along the form. *Half*, *Same* and *Double* set the target from
  what there is. *Adaptive size* puts smaller faces where the form bends. Paint a mask to have more faces there, or
  fewer. *Draw guide lines*, then draw on the form where rows should run. With symmetry on, both sides come out the same.

## SubD
SubD objects are smooth forms shaped by a cage of points, edges and faces, as in Rhino. The SubD menu and the SubD Tools tab hold them.

- **Start:** `SubDBox`, `SubDSphere` and the other shapes, `SubDLoft`, `SubDSweep1`, `SubDSweep2`, `MultiPipe` along lines, or
  `ToSubD` on a mesh or surface. `QuadRemesh` makes an even net of four-sided faces from any object, as a mesh or SubD.
- **Shape:** Ctrl+Shift+click a face, edge or point and drag the gumball. Its dots pull new faces out. `PointsOn` (F10) shows the cage.
- **Faces:** `ExtrudeSubD`, `Inset`, `SubDivide`, `Bridge`, `Fill`, `InsertPoint`, `DeleteFaces`. Delete with an edge or point picked melts the faces beside it into one.
- **Edges:** `Crease` makes edges sharp and `RemoveCrease` smooth again; `Bevel`, `InsertEdge`, `Slide`, `Stitch`. `SelEdgeLoop`, `SelEdgeRing` and `SelFaceLoop` pick whole rows from one edge.
- **Both sides alike:** `Reflect` keeps two halves the same while you work on one; `RemoveSymmetry` ends it.
- **Alike all the way round:** `Radiate` takes one slice from the centre and repeats it, so that a change to one part goes to all; `RadiateFind` finds this from two faces of a SubD that is built that way already. A change that runs into its own copies stays by itself and ends the symmetry.
- `SubDDisplayToggle` switches between the smooth form and its cage. `ToNURBS` turns a SubD into ordinary surfaces. Booleans, fillets
  and other cutting commands do that by themselves. SubD objects are kept in .akr and .3dm files.

## Drafting

The **Drafting** toolbar holds these tools; the Drafting menu and the Text, Dimension and Hatch buttons on the left hold the same ones. Every tool previews what it will make at the mouse, and tools with many options show them in a small window as well as at the command line. The same tools work in the model and on layout pages.

- **Trimming:** `Trim` (cutting objects, then click the parts to remove), `Split` and `Extend` edit curves.
- **Dimensions:** `Dim` makes a level or upright dimension depending on where you put the line. `DimAligned`, `DimRotated`, `DimAngle`, `DimRadius`, `DimDiameter`, `DimOrdinate` and `Centermark` do the rest. `Continue` and `Baseline` make a run of dimensions, and `Object` measures a line, an edge or one side of a polyline. `DimArea`, `DimCurveLength`, `DimVolume` and `DimCreaseAngle` write the figure of an object and rewrite it when the object changes.
- **Words:** `Text`, `Leader`, `Dot`, `Table` (a bar between the cells, a new line for each row) and `TextObject` (letters as curves, surfaces or solids). Double-click a text or a dimension to change its words. In a dimension `<>` stands for the measurement, so `<> TYP` shows `R25 TYP`. `FindText` finds and replaces words in the whole model.
- **Styles:** `AnnotationStyles` opens the list of styles: font, height, arrows, units, feet and inches, second units, tolerances and the scale of the model. **New** starts from a ready style, such as *Feet and inches 1:50*. Changing a style changes everything made with it. The Properties panel can give one dimension or text its own settings, shown with an x that takes them back; `MatchAnnotation` copies them and `DimRemoveOverrides` clears them.
- **Moving the text:** `DimMoveText`, or drag its points with F10; `DimRecenterText` puts it back. Dimensions follow Move, Rotate and Mirror and measure again when scaled.
- **Hatches:** `Hatch` fills closed curves, or the area you click inside. Choose the pattern, scale, rotation and background colour. `HatchBase` moves where the pattern starts, `HatchBoundary` gives the outline back, and the Properties panel changes the rest.
- **Marks:** `RevCloud` draws a revision cloud through points you click, or along a curve. `Arrowhead` puts arrows on the ends of curves.
- **Views as drawings:** `Make2D` turns objects into lines for the current view, the CPlane, or four views in first or third angle projection. Visible, hidden, tangent and cut lines go to layers of their own, and dimensions can come along.
- **On a page:** snap a dimension to the model through a detail and it reads the model's real length.
- **Rhino files:** dimensions, texts, leaders, dots, centre marks, hatches and styles are written to .3dm as Rhino's own kinds, so they can be edited there, and are read back. Tables and areas go out as text and lines. Gradient hatches come in as solid.

## Draft 2D

A drafting screen for people who know GstarCAD or AutoCAD: ribbon on top,
command line below, the same command names and short forms (`L`, `PL`, `C`,
`TR`, `EX`, `O`, `F`, `MI`, `CO`, `M`, `H`, `T`, `DLI`, `LA`, `B`, `I`, `MA` ...).
`HELP` or F1 lists every command with its short forms.

- **Files.** Opens and saves `.dwg` and `.dxf`. DWG is saved in the 2018
  format, and the first save keeps the original beside it as `.bak`. Each
  drawing has a tab. A safety copy is written while you work.
- **Keys.** Space or Enter finishes a step or repeats the last command, Esc
  cancels, F3 snaps, F7 grid, F8 ortho, F9 snap to grid, F10 polar, F11
  tracking, F12 boxes at the cursor, Ctrl+1 properties, Ctrl+0 clean screen.
- **Mouse.** Wheel zooms, wheel-drag pans, double wheel click shows
  everything. Drag right for a window, left for a crossing window, also from on
  top of an object. Drag something that is picked to move it, with Alt to copy
  it. Tab locks the direction from the last point. Right-click
  for a menu, Shift+right-click for one-time snaps.
- **Lengths.** Plain numbers are in the drawing's units. `5'6"` and `5'-6 1/2"`
  work in drawings made in inches. `@100<45` and `@50,0` are relative.
- **Sheets.** The tabs at the bottom. `MV` places a view, `VPSCALE` sets its
  scale, `PLOT` prints or makes a PDF of one sheet or all of them.
  Double-click inside a view to work on the model through it, and outside it to
  come back. Tick *View locked* in Properties to keep its scale.
- **Picking.** The funnel in the status bar limits picking to the kinds of
  objects you tick. `QSELECT` picks by any property, such as length over 300.
- **Attached drawings and pictures.** `XATTACH` and `IMAGEATTACH`, or the Insert
  tab. `XREF` lists them, with Reload, Unload, Bind and Detach. `XCLIP` shows
  only a part. Files are found beside the drawing first.
- **Snaps.** The first point of a command is free unless a snap point is really
  close. Perpendicular is off until you tick it in `DSETTINGS`.
- **Dimensions** are the ones of the 3D screen: `DIM` asks the same questions, uses the same
  styles and draws the same lines and letters. GstarCAD's names start them too (`DLI`, `DAL`,
  `DAN`, `DRA`, `DOR`). `DIMSTYLE` opens the one list of annotation styles both screens share.
  Properties shows every setting of a dimension; what it has of its own can be taken back with x.
- **Hatches.** With `HATCH` running, move over an area to see it filled; click to keep it. The
  window beside it changes the pattern, evenly spaced lines or tiles, colours, a colour behind,
  transparency, where the pattern starts, what happens to islands, and gaps to close, at once and
  on everything picked so far. *Fit* takes the scale from the size of the area. When no area is
  found, red circles show the open ends. Double-click a hatch to change it, add areas or take some out.
  Hatches follow the objects around them; *Follows its edge* turns it off.
- **Express tab.** Text along an arc, a clear patch behind text, trimming all on one
  side of a curve, several stretches at once, filling an area with a block,
  distances that follow the cursor (`RAPIDDIST`), and tables of areas
  (`AREATABLE`) or of everything in the drawing (`DATAEXTRACTION`).
- **Compare.** `COMPARE` puts this drawing and another in a new tab: red is only
  here, green only there, yellow boxes show where.
- **Other drawings.** `ADCENTER` (Ctrl+2) takes blocks, layers and styles from another
  drawing. `TOOLPALETTES` (Ctrl+3) keeps blocks and hatches at hand.
- **Repeating work.** `ACTRECORD` writes down what you do until `ACTSTOP`, and
  `SCRIPT` plays it. `ALIASEDIT` makes your own short forms. `AUTOLAYER` puts
  dimensions, hatches and texts on their own layers. `SYSVDLG` lists settings
  by name, such as `LTSCALE`, which can also be typed as they are.
- **PDF files.** `PDFATTACH` puts a page in the drawing to draw over, at its own
  size. `PDFIMPORT` turns a page into lines, hatches, texts and pictures.
- **Constraints and named sizes.** The Parametric tab. `AUTOCONSTRAIN` ties
  corners and right angles together, the `GC...` commands set one rule each and
  the `DC...` commands a size. A size can be a sum of others, as in
  `width/2 - 18`. `PARAMETERS` lists them all; click a size to change it.
- **Text.** A text keeps the fonts, heights, colours, underlines, lists and stacked fractions it was made with, also when you
  edit its words. Type them as codes: `1\S1/2;` for a stacked half, `{\H1.5x;Title}` for larger letters, `%%c` for Ø, `%%d` for °,
  `%%p` for ±, `%%u` for underlined. Letters of SHX fonts are taken from the font files beside the drawing, or from GstarCAD or
  another drafting program on the same computer. Design Studio has no such files of its own and uses a plain stroke font without them.
- **Texts that update by themselves.** `FIELD` puts in the area of a room, the
  length of a line, a date, the sheet's name or number. They follow the drawing.
- **Views of any outline.** `VPCLIP` cuts a view on a sheet to a circle or any
  closed shape.
- **Sheet sets.** `SHEETSET` (Ctrl+4) lists the sheets of a whole job from many
  drawings, in groups. It opens, numbers and adds sheets, plots them all into
  one PDF, and puts the list on a sheet as a table. Fields such as *Number in
  the sheet set* fill in a title block. The list is a small `.aksheets` file
  beside the drawings.
- **Spelling.** `SPELL` goes through the texts and learns your own words.
- **Routines and scripts.** `APPLOAD` loads AutoLISP routines (`.lsp`) and
  scripts (`.scr`) as commands, each time Design Studio starts if you tick it. Two to
  try are in `examples/lisp`: `SHELVES` and `LENGTHS`. An expression such as
  `(* 2 1220)` can be typed in the command line. A whole routine is one step to
  undo. Compiled files (`.fas`, `.vlx`, `.arx`, `.grx`), dialog boxes in DCL and most
  `vla-` functions do not run. Load only files from people you trust.
- **Old DXF files**, as cutting machines write them, open and can be saved as DWG.
- **Not there yet.** Tables are saved as lines and text. Sheet sets of other
  programs (`.dst`) can't be read. The full list is in
  [parity/GSTAR_COMMANDS.md](parity/GSTAR_COMMANDS.md).

## One file for 2D and 3D

The 2D drafting screen and the 3D screen are two looks at the same file.

- Lines, arcs, circles, ellipses, polylines, splines and points are the same objects on both. Draw or change
  them on either screen.
- Dimensions and leaders are the same objects on both, with one list of styles. Draw or change them on either screen.
- Text, hatches and block inserts are seen in 3D and changed in 2D.
- Solids, surfaces and meshes are seen from above in 2D, in grey.
- **Save** on the 3D screen writes a Rhino file (.3dm) that Rhino 7 and newer open. It keeps everything,
  the drawing too.
- **Save** on the drafting screen writes a DWG. A DWG holds the drawing only, so when there are 3D objects a
  .3dm with the same name is saved beside it. Opening either one brings up both.
- Once a piece of work has both files, each save brings the other up to date. A file another program has
  changed since is left as it is.
- A .3dm that Rhino saved is opened as Rhino left it. Before Design Studio first saves over it, a copy is kept as
  "name original.3dm". Each save keeps the version before as .3dmbak.
- Older .akr files open as before and stay .akr unless you use **Save as**.
- .ish files are packed, so they are several times smaller. Design Studio 0.6.3 and older cannot open a packed one:
  for those, use **Save as** and pick *Design Studio 0.6.3 and older* (.akr).
- Each drawing tab has its own 3D model. Closing asks once for each file with unsaved work.

## Drawing sheets

In the Model 3D persona, the *Sheets* tab makes sheets (A4 to A0) with views of
the selection, or of everything when nothing is selected. *Standard* places
Front, Top and a side view in first-angle projection (or third-angle) with an
isometric view in the free corner, at a standard scale that fits. Fill in the
title block fields once for all sheets. *Show sheet* previews it on screen and
*Export PDF* writes every sheet as a vector PDF. From the command line:
`Sheet A3 Standard First`, `TitleBlock Title "Base cabinet"`, `ExportPDF cabinet.pdf`.

## Materials

Tick *Rendered* above the views to see materials, light and shadows. The *Materials* tab on the right shows the ones
in this file; *Library* opens about 70 ready ones (woods, metals, stone, brick, tiles, glass, paint, fabric, laminate).

- **Give a material:** drag it onto an object, or select objects and double-click it. *To layer* gives it to a layer: everything
  on it that has no material of its own shows it. `MaterialByLayer` takes an object's own away. Hold Ctrl+Shift and pick single faces first to give them another one.
- **Change it:** click it and use the editor below: colour, gloss, metallic, reflectivity, transparency, lacquer, sheen, glow.
  Click a number to type it, drag to slide it. A drag is one step for Undo.
- **Textures:** for colour, bump, roughness, metallic, opacity and glow, each a pattern (wood, brick, tiles, marble, stone,
  concrete, fabric and more) or a picture of your own. The picture is kept inside the file.
- **Laid at real size:** *Size* is the width of one repeat in millimetres. Wood runs along the length of a part, shows its end
  grain, and turns with the part. *GrainDirection* or *Turn the grain* sets it another way.
- Sizes are millimetres in every file, whatever its unit. An object's new material leaves single faces that have one of their own;
  *Remove them all* in Properties (`RemoveFaceMaterials`) takes those away.
- **From pictures you downloaded:** *... > From a folder of pictures*. Colour, roughness, metallic, normal and the rest are found by
  their names (`MaterialFromPictures`). Pictures can be PNG, JPG, BMP, TGA, TIFF, HDR, EXR, DDS, GIF or PSD. Drop one on an object in a view to show it there.
- **Two in one:** the types *DoubleSided* (one material for the front of a surface, one for the back) and *Blend* (one over another, evenly
  or by a picture).
- **Blocks:** `MaterialByParent` makes a block's parts take the material given to each use of the block.
- **Decals:** `ApplyDecal` sticks a label, sign or logo on objects, flat, round a cylinder, on a ball or over a surface. *Properties > Material >
  Decals* lists them: transparency, which side, place, size and order.
- **Pictures painted in another program:** `ExportBitmaps` saves them, `RefreshAllTextures` reads the changed ones again, `ReplacePicture` puts another
  file in place of one. A red corner in the Materials panel marks a material whose picture can't be found.
- **Your own library:** right-click a material, *Add to my library*. It is then in *Library > Yours* for every file.
- Typed: `AssignMaterial`, `AssignTexture`, `NewMaterial`, `SetMaterial`, `SetMaterialTexture`, `SelMaterialName`,
  `RenderMergeIdenticalMaterials`, `ExportMaterial` and `ImportMaterial` (one material as an `.akm` file).

## Rendering
- `Render` opens a window where the picture grows clearer as it works; stop when it is good enough, then save or copy it. `RenderInWindow`
  renders a part of the view in place, `RenderArctic` shows the form in white. Size, quality and the background are in the Rendering panel (`RenderSettings`).
- **Lights:** `PointLight`, `Spotlight`, `LinearLight`, `RectangularLight` and `DirectionalLight`, listed in the panel's *Lights* tab.
  `EditLightByLooking` aims a light by looking from it. `Sun` sets the sun by place, day and hour; `GroundPlane` puts a floor under the model.
- **Several views:** `BatchRenderNamedViews` renders every saved view into a folder.
- **Animations:** `SetTurntableAnimation`, `SetPathAnimation`, `SetFlythroughAnimation`, `SetOneDaySunAnimation` and `SetSeasonalSunAnimation` set one up,
  `PlayAnimation` shows it and `RecordAnimation` saves its pictures with a page that plays them.
- The processor does the work, so large pictures take a while.

## Texture mapping

*Properties > Texture mapping* says how textures lie on the selected objects: *Planar*, *Box*, *Cylindrical*, *Spherical*,
*Surface*, *Unwrapped*, from another surface, or the same as another object. Each has a size, a place, a repeat, an offset and
a rotation, and an object can have several, one to a channel. A texture uses the channel written in its settings.

- *Handles* (`MappingWidget`) shows the mapping in the views: arrows move it, arcs turn it, squares size it.
- `Unwrap` lays the faces flat, cut along edges you pick or by itself. `UVEditor` then moves, turns, sizes and packs the
  pieces over the picture, and saves their outline as a drawing or a picture to paint on. *Points* moves single points; *Pin* holds them
  while *Relax* lays the rest flat again.
- Meshes are mapped and unwrapped like surfaces. `Unwrap` with *Together* lays several parts on one picture.
- Real-size textures with channel 0 always go by the part's own axes, whatever mappings it has.
- The mapping goes with the object when it is moved, turned, scaled or mirrored.

## Files

*File > Open or import* reads `.ish`, `.akr`, `.3dm`, `.skp`, `.step`/`.stp` and
`.iges`/`.igs` (you can also drop files on the window). *Save* writes `.akr`,
which keeps everything, including the node graph, materials and the pictures they use. *Export* writes `.3dm`,
STEP, IGES, STL, DXF and SVG — all objects or only the selection — and PDF
(the drawing sheets, or the Top view when there are none).

**SketchUp files** (`.skp`) are read and rebuilt: faces become flat surfaces and closed ones solids, circles and arcs
true curves, smoothed round shapes true cylinders, cones and spheres, components blocks, groups groups, tags layers,
and materials and their pictures materials placed as they were. Scenes become named views, section planes clipping
planes (switched off, on a layer of their own), and guides, text and dimensions come too. The command line says what
came in and what did not.

A flat face comes in as one face, also where the file holds it as several: parts split by lines SketchUp hides or
softens, and the triangles of models made from meshes. Lines you can see in SketchUp between larger faces stay. On
opening a `.skp`, a small window lets you turn either off, and leave out loose lines, text and dimensions, guides,
section planes or hidden things. It remembers your choice.

Design Studio does not write `.skp`. The reader is [OpenSKP](https://github.com/iamahsanmehmood/openskp), an open-source
reading of the format that is not from or endorsed by Trimble, so keep the original file.

Materials, their pictures, decals and the texture mapping also go through `.3dm`. Patterns are written as pictures, so other
programs show them too. What was changed in Rhino is kept when the file comes back. A blend goes to Rhino as a mean of its two
materials and a two-sided material as its front; Design Studio reads both back whole.

`Worksession Attach` shows another file behind this one: locked, but there to snap to. `Worksession Refresh` reads it again after someone has saved it. `STEPTree`, `StepUnitsAndTolerance` and `IGESStudy` tell what is in such a file before you open it, and `Rescue3dmFile` brings in what can still be read of a damaged Rhino file.

### Options, notes and copies

- `Options` holds the settings of the file (units, tolerance, scales) and of Design Studio, listed as Rhino lists them: Advanced (every setting by name), Alerter, Aliases, Appearance, Display Modes, the drafting screen, Files, General, Keyboard; under Modeling Aids Snaps, Nudge, SmartTrack and Guides, Cursor ToolTips and Gumball; then Mouse, Rendering, Selection Menu, Toolbars and View. The box at its top finds a page by what is on it.
- Unsaved work is kept soon after each change and every 10 minutes. If Design Studio closes by accident or
  with a fault, `Autosave Recover` opens the newest copy.
- **A long command** shows a small window with its name and the time. **Esc** cancels it and leaves
  the model as it was before. Some steps of the geometry kernel cannot be stopped part way: after
  three seconds **Shift+Esc** starts Design Studio again with the model as it was before the command (undo
  steps from before are lost). Commands on the 2D drafting screen and saving or exporting cannot be
  cancelled this way.
- **Drawings and exports** (steel drawings, NC files, plate DXFs, IFC, STEP and IGES) are written beside your work: go on
  modelling, and the file shows the model as it was when you asked. A small window at the bottom says what is being
  written and for how long; its **Stop** leaves the older file as it was. Several are written one after the other.
- `IncrementalSave` saves as the next number, `SaveACopy` leaves you in the file you had, `SaveAsTemplate` makes new files start as this one, `Revert` goes back to the saved file.
- `Notes` and `DocumentText` are kept with the file. `Macros` keeps lists of commands to run again.
- `UndoMultiple` takes several steps back; `UndoSelected` takes back only the last change of the objects you pick.

## Nodes

Press **Nodes** in the top bar. Right-click the canvas to add nodes, drag from
an output dot to an input dot to connect, drag a node's title to move it,
Delete removes the selected node. Shapes from nodes set to *show* appear in
the model and update when a slider changes. The Python node gets inputs `x`,
`y`, `z`; the variables named in its *outputs* field (default `a`) become its
outputs.

## Grasshopper

**View > Grasshopper** runs your own Grasshopper definitions in the Rhino on this
computer and keeps their result in the model. See [GRASSHOPPER.md](GRASSHOPPER.md).

## AI

The *AI* tab lets an AI work in the open drawing and model, and connects Claude, ChatGPT's
desktop app and others with one press.
See [AI.md](AI.md). The same scripts run without a window with `design-studio-cli`: see [CLI.md](CLI.md).

## Python

The *Python* tab runs scripts against the open document as one undo step.
See `examples/profiles.py` and the functions in `python/src/bindings.cpp`
(`ak.box`, `ak.cylinder`, `ak.difference`, `ak.fillet`, `ak.flat_profile`,
`ak.volume`, `ak.run("any command line")` …).

## Layers

`Layer` opens the Layers window (it also sits in the side panel). Click a cell to change it: on, lock, colour, material,
linetype, print colour, print width, section style. F2 renames, Delete removes, dragging or the arrows re-order, and a
layer can hold sublayers. With a layout open, more columns set what the layer looks like on that page, or in the detail
being worked in. `PrintDisplay` shows print colours and widths on screen
(`PrintDisplay Color Display` keeps the display colours).

## Layouts and printing

- The tabs under the views are the model and the pages. **+** makes a page; right-click a tab for the rest.
- A detail is a window on the page that shows the model: `Detail`, then two corners. Double-click it to work inside, and
  double-click outside it to go back to the page.
- Select a detail to set its scale, lock, view and display mode in Properties. Turn on **Locked** once the scale is right.
- `FromDetail` makes the next view of the same drawing: pick a detail, then a place right, left, above or below it. The new one shows the
  view that belongs there (first or third angle), at the same scale and in line.
- `CopyViewportToDetail` makes a detail that shows what a model view shows, or gives that view to the selected details;
  `CopyDetailToViewport` takes a detail's view back to the model.
- Scales can be typed as they are written on drawings, `1:35` or `1/4"=1'-0"`, in Properties, in `DetailDrawingScale` and in the `Scale` option of `Detail`.
- `HideInDetail`, `HideLayersInDetail` and the Layers window's detail columns hide things in one detail only; `HideInOtherDetails` leaves them in the active one alone.
- `ChangeSpace` moves objects between the page and the model and keeps them where they appear.
- Dimensions drawn on a page over a detail read the model's lengths.
- `AddTitleBlock` draws a border and a title block of ordinary lines and texts. Its texts read the layout's own words first (Layout properties,
  **Layout text**, or `LayoutUserText`), then those of the file (`TitleBlock`). Any text can read them: `%<LayoutUserText("Title")>%`.
  `ExportLayoutUserText` and `ImportLayoutUserText` take the words of all pages to a CSV table and back. A title block can also be a block of your own.
- `ImportLayout` brings pages from another file with their blocks, linetypes, hatches and materials; details keep their scale when the units differ.
- **Ctrl+P** prints layouts, or a model view: choose the paper, what prints (the view, its extents or a window you drag), the scale and
  the place on the paper. On Windows it goes to a PDF or a printer. Everything prints at true size: a 1000 mm part in a 1:10 detail measures 100 mm on paper, and a 0.5 mm line is 0.5 mm wide.
  In the PDF viewer, print at "Actual size".
- The file's ending says what is made: PDF, SVG, PNG or JPG, as one PDF or a file for every layout. The window can also print on other paper (a check print,
  not to scale), in black only, with a line of text at the top or bottom (file name, date, page number), and keep its settings under a name in the file.
  `-Print` does the same from the command line: `-Print set.pdf 2-5 BlackOnly OnePerLayout`.
- **New sheet from template** (Layout menu, or `-SheetTemplate`; `SHEETTEMPLATE` in the drawing) makes a page with a border and
  title block on any paper size, either way round. Your own templates are `.shtemplate` files; see
  [SHEET_TEMPLATES.md](SHEET_TEMPLATES.md).
- **Printing to a printer or plotter** (3D and drawing alike): under *Destination* pick the printer and its paper, open the
  driver's settings for tray, quality or edge-to-edge printing, and print a test sheet. Type what its 200 mm lines really
  measure and later prints are corrected. *Cut marks* and *bleed* print on larger paper for trimming to size.
- **Plot styles.** Choose monochrome, grayscale or a `.ctb` file to set what each drawing colour prints as, and how wide.
  Without one, line widths come from the layers and objects. `.stb` tables are not read.
- `ViewCaptureToFile` saves a picture of a view (`1920x1080 Transparent NoGrid NoAxes`, .png or .jpg), or of the page when a layout is open.

## Clipping planes

- `ClippingPlane` cuts the view it is drawn in, as in Rhino. Its options make it upright (`Shape=Vertical`: two ends and a height),
  from its middle or by three points, give it a depth, or make it cut every view.
- Select one and look in Properties: **Custom depth** leaves only a slice behind the plane (0 shows the cut alone), **Objects clipped**
  limits it to chosen objects and layers or leaves them whole, and **Views clipped** has every view and every detail.
- `EnableClippingPlane` and `DisableClippingPlane` work on the view being worked in; `AllViews=Yes` does them all.
  `SelClippingPlaneInViewport` selects the planes that cut a view, and `ClearClippingSections` takes them off it.

### Drawings of sections

`ClippingDrawings` lays what a clipping plane cuts flat on the construction plane, with hatches and what is seen behind it. `UpdateClippingDrawings` draws them again after the model changed. `ExtractClippingSections` gives curves in place, `ExtractClippingSlices` surfaces.

Flat objects have a draw order: `BringToFront`, `BringForward`, `SendBackward`, `SendToBack`.
