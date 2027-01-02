# Changes

## Next

- Mesh to STEP (the Wrap tab), dense scans: a new engine. It lays one smooth net of four-sided patches over the whole scan and
  fits them all at once, so the surfaces are smooth across every join and keep fine detail. It takes two or three minutes where the
  old one took many. Meshes of fewer than 50,000 triangles are wrapped as before. *AutoSurface Method=Old* is the old engine.
  It looks over its own result, mends the places where the surfaces have left the scan, and names in its report any it
  could not. Where a narrow ridge crosses patches too large for it, those patches alone get twice the control points each way. A long slight edge beside a flat face, such as where a plinth meets the form, is kept without dents below it.
  Not yet: sharp folds inside a scan are rounded off, and such a line still looks a little ragged in close-up (about a
  millimetre on a scan of some metres). Tested on Linux only.
- Fixed: curved faces showed their triangles in Shaded views, most of all on wrapped scans. They are now lit by the surfaces'
  own shape, and a shape of very many free-form faces gets finer triangles, also when it comes from an older .ish file. Such files take longer to open.
- Fixed: wrapped scans looked blotchy in places such as lips. Patches of four sides are now drawn as even grids of
  triangles, which are smoother. The triangles run along a ridge that crosses a patch aslant, so it no longer looks
  saw-toothed. Where a patch turns sharply in one part it gets more of them, so that no small stars or dark nicks show
  there; large wrapped scans take about a second longer to draw and more memory. A faint mark a few centimetres long can
  still show in close-up.
- Fixed: a curve turned into points could cut across an S-shaped stretch. This touched DXF export, sections, drawing sheets,
  Make2D and printing.
- Fixed: a steel model exported to STEP or IGES came out empty. Members, plates and bolts now go out as exact solids,
  with their holes.
- Fixed: **Clash** found nothing between steel parts. It now works on the exact solids, on several processor cores, and
  Esc stops it. Steel that only rests against other steel is counted apart, and a bolt group is not held against what
  it bolts. Objects that are only mesh are not checked, and it says how many.
- Large steel models take less memory: equal bolt groups share one shape, and equal parts and bolts share one copy on
  the graphics card. In STEP each shape is written once and placed many times: on the test computer 2,000 bolted joints
  took 4 seconds and a 28 MB file.
- IFC with steel writes a part or bolt group that repeats once and places it where each stands. A model of 500 joints
  went from 48 MB to 3 MB.
- Fixed: bolt groups in IFC had one value too many for IFC4.
- Steel drawings export about six times faster: the marks and assemblies are worked out once for the set.
- Bolts and welds too far away to be seen are not drawn; they come back as you zoom in, and picked ones always show.
- Saving again is quicker: only the shapes that changed since the last save are written anew.
- Fixed: steel inside a block lost its bolts and holes.
- Fixed: in a file in metres, inches or feet, Structural mode drew profiles, plates and bolts far too large. Steel is
  now kept in millimetres whatever the file's unit: points you pick or type follow the unit, and sizes, spacings,
  levels and lengths are mm. Changing the unit leaves steel the size it is. Steel drawn in such a file before this is
  read as millimetres and may need drawing again.
- Fixed: changing the unit, or exporting from a file in another unit, closed the program when a block held steel or a
  mesh, and was refused when a block sat at the origin.
- Fixed: the grid's names stood in the wrong places on a turned grid.
- You can go on working while steel drawings, NC files, plate DXFs, IFC, STEP and IGES are written. They show the model
  as it was when you asked. A small window says what is being written and has **Stop**; a file that is stopped or fails
  leaves the older one as it was, and closing the program waits for what is not finished. Scripts, AI apps and the
  command line wait for the file as before.
- Walls with openings, slabs, boxes, plates and BIM elements with only flat faces are kept as numbers. A wall with three
  openings takes 5 KB instead of 105 KB, and is drawn straight from them. The exact solid is made when a command needs
  it, in well under a millisecond. Files are the same as before. Parts with curves, such as pipes and round columns, are
  kept as they were.

## 0.7.0 (31 Dec 2026)

- Added: **Split Bent** on the Nesting screen's Parts tab. Strongly bent strips are cut in two where it saves most sheet, with
  an arrow and a notch as joint, and named a and b. You set how many, and the shortest piece. *Join Again* puts them back.
  Its tests pass on Windows; the button itself has not been tried there by hand yet.
- Nesting, ribbons: each spot is offered twice as many waiting parts, and more is tried in the same time.
- Nesting: the last sheet is pushed to one end also on a busy or slow computer.
- Fixed: on the Nesting screen, *Use as Sheet* on several parts closed the program. The row of buttons under the tabs is no longer
  cut off, and areas are in square metres.
- Mesh to STEP (the Wrap tab): a dense scan is followed much closer unless you give a tolerance, thin tongues, lips and tips get
  patches of their own, and no patch is thrown far off the form. Patches stay joined where a stray point is brought back.
  Curved plates keep to their mesh as closely as asked, their edges too.
- Fixed: Wrap closed the program on some dense scans (one with 1.2 million triangles).
- BIM's ribbon is laid out as Revit's: its tabs, panels, tool names and two-letter keys, a Modify tab for what is selected, an options bar and
  a view control bar. View, User Interface, Interface… puts the old tabs back. The icons are Lapin's own.
- BIM, services: layers for each plan, pipe and duct types with their fittings, risers, an isometric, checks and take-offs
  (docs/BIM_MEP.md). Water pipes run indoors and enter once; circuit names and room names keep clear of the drawing and of each other.
- The AI assistant and AI apps reach all of Structural mode: every cut, joint setting, assembly, numbering and drawing
  call; a summary of the steel with what needs checking; pictures of a joint, assembly, elevation or plan, and part
  marks on 3D pictures. In the AI tab: starters, what is picked in words, **Ask AI** on a right click, and a click on
  what was done shows it. AI apps get five ready commands. See docs/AI.md.
- Fixed: in the window the AI could not place steel columns or beams, or export cutting files into an existing folder.
- Fixed: an AI app allowed only to look could still change numbering, drawings, pages or materials.
- Fixed: typing more bolt rows than a section holds was not reported.
- Structural mode, a first version: a fifth screen for steel detailing, set out for people who use Tekla Structures.
  Grids, columns, beams, braces and plates from Indian, European and American section tables; bolts, welds and cuts;
  numbered connection components (end plate, shear plate, clip angle, gusset, splice, haunch, base plate and more)
  that follow their members, each with a dialog, picture and saved settings; Tekla's keys, selection switches,
  drag handles, a small toolbar by the pick and views along grid lines; equal pieces numbered alike; single part, assembly, connection and general arrangement
  drawings; DSTV and DXF cutting files, lists and IFC. Scripts and AI apps have `steel.*`, the terminal
  `design-studio-cli steel`. New pieces are IS2062 and joints start with M16 8.8 bolts. It does no design checks.
  See docs/STRUCTURAL.md.
- Fixed: on Windows an ellipsoid, and other free-form shapes, could be measured a little short (39.83 mm for 40).
- Fixed: a script whose command failed could close the program instead of showing the error.
- Fixed: a value with spaces typed for a command option (such as a list of spacings) is taken whole.

Large files, step 1 of making them light and quick. Nothing changes in how you draw or model.
- Changed: `.ish` files are packed and several times smaller. Older `.ish` files open as before. Design Studio 0.6.3 and
  older cannot open the packed ones: *Save as* has a kind for them (`.akr`), which holds the same.
- STEP files with many objects are written much faster: the time no longer grows with the square of the number.
- Repeated blocks, and repeated parts in STEP files, share one shape on the screen, turned ones too, so each more takes very
  little memory. Not yet: scaled or mirrored uses, polygon meshes, and what *Copy* and *Array* make.
- Every object keeps its screen triangles once in memory instead of twice.
- Very large drawings: what is near the cursor is found with a search tree, also while the drawing changes.
- Fixed: picking a block with a lasso, fence or brush in window mode took it when only one of its parts was inside.
- Text of a drawing in 3D keeps each letter once: in a test a short text takes about 7 KB instead of 400 KB and is made
  more than ten times faster, also after the file is opened again.
- Every object in 3D takes much less memory: its record went from 2.8 KB to 0.6 KB, so a line in 3D takes 1.4 KB
  instead of 3.5.
- A large 2D drawing takes about 30 % less memory, and after an edit only what changed is sent to the graphics again.
- Fixed: hiding one object of a 2D drawing while showing another could leave the screen as it was.
- Large models save about twice as fast and open sooner: shapes are written and read on several processor cores.
- The safety copy of unsaved work holds up the window less: it is packed and written while you go on.
- Close up on a large model, what lies beside the view is no longer drawn. With 20,000 small solids a picture close up
  took half the time on the test computer. Not yet: repeated blocks.
- For developers: `akriti_speed` measures large files, and `ctest` runs a small one as the test `speed`.

## 0.6.3 (30 Dec 2026)
- Sculpt: strokes can wrap round the other polygroups instead of passing through them (Wrap, on the Sculpt tab), with a
  gap you can set. It works between separate pieces, groups of one surface, thin sheets and mirrored halves.
- Sculpt: the polygroups are in a list on the panel, to name, add and paint, hide, tick in the view and merge. Several
  meshes opened together are a group each. DynaMesh can keep polygroups apart. They are kept with the mesh in the file.
- Sculpt: a piece that already sinks into another a little can be lifted clear of it.
- Fixed: an error on one of the nester's threads, such as too little memory, closed the program. Nesting now stops with
  a message, and the layouts found so far stay.
- Added: when the program did not close properly, its log is kept as `crash-log-<date>-<time>.txt` in the settings folder.
- Changed: Sculpt is no longer a mode to be accepted or discarded. Esc, *Leave* or simply another tool goes out and
  the work stays; a brush, the Sculpt tab or `Sculpt` goes back in, with the undo steps, levels, mask, polygroups and
  layers as they were (until the file is closed). A click on another mesh goes on with that one. *Discard* puts the
  mesh back as it was on coming in, and Undo brings even that work back.
- AI apps (MCP) and the AI tab work while a mesh is being sculpted. They see the sculpt as it is and may change it, or
  anything else; Undo in the sculpt goes back through strokes and their steps in turn. The AI tab stands beside the
  sculpt tools on the right.
- Saving, exporting and commands that ask for nothing no longer end a sculpt, and the copy autosave keeps holds the
  sculpting under way.
- AI apps work in every mode through the one connection: also on the Sketch screen (draw, read, take a picture, turn a sketch into
  an exact 2D drawing, draw over a view) and with the sculpt brushes (SculptStroke).
- Full access for AI apps from the start also covers work without a window and plain text files (csv, txt and the like), and Connect
  turns off the AI app's own question at each step where the app has a setting for it.
- Several AI chats and files at once: a command you are half way through no longer holds up a chat in another file, the list of
  open files answers during a long script, eight files can be open without a window (was four), and a file that was changed
  meanwhile is not saved over.
- Fixed: a change made by an AI while the BIM screen was up loaded the whole model there again, and the AI's undo did not reach it.
- Fixed: an .ish file opened by an AI took the place of the model on the screen instead of getting a tab of its own.
- BIM, Revit libraries: a folder of Revit families, such as Revit's own library for India or the US, is added once in Library… and is then in
  BIM's type lists and under Studio > Revit library…. Templates give their wall types. Command `RevitLibrary`.
- Parabola3Pt has PickOrder; Convert to lines has MinLength.
- Pipe can take sizes part way along the rail (Radii=0.5:3).
- Offset can take only a piece of a curve (SubCrv); SoftEditSrf can be held to the normal or the vertical (Direction).
- TweenCurves has Refit; FitCrv keeps sharp corners with AngleTolerance.
- Pyramid and Ellipsoid can stand upright (Vertical) or go around a curve (AroundCurve).
- Section and CSec can take several section lines in one run (Several).
- Hide and Lock can keep a set under a name (Name=), brought back with ShowNamed and UnlockNamed.
- Changed: mesh to STEP (Wrap) keeps far more of small shapes such as eyes and eyelids, without ripples on the smooth
  parts round them. It looks for surfaces that fold over or run through each other and mends them, and no surface
  comes back to itself at a corner any more, so that the solids can be split, trimmed and edited.
- CurveBoolean has SimplifyCurves; Convert has SimplifyInput; OffsetCrvOnSrf has ThroughPoint.
- MeshSphere and SubDSphere can be drawn by 2Point or 3Point.
- SubCrv and ExtractSubCrv have FromMidpoint and MarkEnds; CurveThroughPolyline has CurveType and Degree.
- Helix and Spiral can wind round a curve (AroundCurve).
- ArraySrf can spread copies over any one face of a solid or polysurface.
- MeshBox and SubDBox can make a cube (Cube).
- InsertEdge puts a row in for each edge picked; PlaceHole can mirror the curve (Flip).
- Rib can make ribs from several curves in one run.
- While editing a block in place, RemoveFromBlock takes objects out of it and leaves them in the model.
- LayerState can take the layer states of another file (Import).
- ExtractIsocurve can take several places in one run (Several).
- Split can cut curves where they only seem to cross (ApparentIntersections).
- MoveEdge can move several edges and keep to one axis (Along).
- Project can go along two points (Direction); HandleCurve shows the curve while drawn and can close it; Spiral takes diameters.
- A block can be copied under a new name (DuplicateBlock) and written to a file of its own (ExportBlock), from the block manager too.
- OrientCrvToEdge keeps the angle of a curve that already stands on the edge.
- ExtrudeCrv and ExtrudeSrf can go up to a surface (ToBoundary).
- Nudge steps are in the file's own units (1 inch in an inch file, no longer 1 mm), and each nudge says how far it went.
- UntrimHoles can fill only small holes (MaximumEdgeLength); CurveThroughPt can take the points as control points; MoveFace can move several faces.
- The Point snap takes shown control and edit points, and the places blocks were inserted.
- The Circle, Ellipse, Rectangle and Polygon tools and menu entries list the ways to draw them; What gives each object's size.
- CutPlane can go through three points, or lie level with the construction plane.
- Rectangle and Plane can start from the middle of an edge; Catenary can go by chain length or through a point; Hyperbola can show its asymptotes.
- Untrim AllSimilar takes every hole of the picked size; RoundHole can drill along two points; ArrayHole can slant its grid.
- DraftCurve: curves where surfaces turn through a draft angle (0 is the parting line).
- AddToGroup can name the group; RemoveFromGroup has Copy.
- Stretch has Length, to type the new length.
- Ribbon takes a point to go through, on whichever side you click.
- RemoveKnot, InsertControlPoint and RemoveControlPoint take several places in one go (Several).
- A star's inner radius has a default on Enter; a polygon by its Edge has Flip.
- SplitFace can pull the cutting curves onto the face first (Pull).
- Copy takes picked faces, edges and vertices. OffsetMultiple has Corner. Intersect joins pieces within the file's tolerance.
- BIM, services: Connect fixtures joins a floor's fixtures, lights, sockets and machines to their sources round the walls, with falling
  drains, circuits and a proposal shown first; Apply sizes, Boards and phases (R, Y, B), a board schedule and a single-line diagram; pumps,
  tanks, geysers, air conditioners, DG sets and other equipment that connects; Indian starting values (docs/BIM_MEP.md).
- BIM, families: families made in 3D have a width, depth and height to change, with formulas, named sizes and materials; doors and windows
  have handles in 3D, and buttons to edit their type or make one of their size; a door or window family goes into the wall clicked.
- BIM opens Revit families (.rfa, saved by Revit 2020 or later) with their materials, types and sizes.
- AI apps: a box in the connection's settings, not ticked, lets the app work in Design Studio without asking at each step; pictures of
  BIM plans; the time BIM takes to start no longer counts against a script. Coming back from BIM to 3D is quicker.
- AreaMoments and VolumeMoments give a total for several objects and the figures about the world axes.
- Section and SectionZ take curves too and give the points where they are crossed.
- SimplifyCrv takes a curve made of lines and arcs (as imported drawings often are) apart into real lines and arcs.
- BooleanUnion leaves solids that meet none of the others as their own objects.
- SelLast takes what the last command changed, not only what it made.
- ExtrudeMesh and MakeHole can go the way two points do (Direction=Points).
- Convert has MaxLength, OffsetCrvOnSrf has Number, Match has Merge.
- Typing Midpoint, Center, Intersection and the other long snap names works too.
- Drape has Spacing, SamplesV and Objects=Selected.
- BlockBasePoint sets a block's base point without moving its uses. Curvature has MarkCurvature.
- InsertKnot and InsertEditPoint take several places in one go (Several).
- SubCrv and ExtractSubCrv take a length instead of the end point. Cylinders, cones, tubes and tori can fit their base to points.
- ToSubD, SubDLoft, the SubD sweeps and Stitch show the result and wait for Enter.
- Contour gives points on curves, and Range=Yes stops at the two points given.
- The selection filter has blocks, hatches, SubD, point clouds and lights too, and SelAll follows it.
- UntrimHoles takes a single hole when you pick its edge. ProjectToCPlane flattens blocks into lines.
- A misspelt command is answered with the nearest one. A command's choices are offered again next time.
- Pull goes onto meshes. OffsetCrvOnSrf has Flip. EndBulge takes factors outside 0 to 1.
- MeshSplit and MeshTrim can cut with curves. SetAnnotationStyle can copy another style (CopyFrom) and scale all sizes (ScaleSizes).
- Paraboloid has MarkFocus. New materials: more metals and a few cut stones.
- Push Pull mode: Scale has grips that stretch one side or two; Follow Me runs a shape round a face; a double-click
  takes a face with its edges and a third click all that is joined; Delete and Move (with Ctrl, a copy) work on what
  was picked; Shift and Ctrl with the Eraser hide and soften edges (`UnhideEdges` brings them back).
- Push Pull mode, closer to SketchUp: Ctrl works when held through the click; Move stretches a face, edge or corner;
  Offset repeats on double-click; Rotate makes arrays; Ctrl draws rectangles and scales from the middle; the arrow
  keys no longer turn the view while they lock a direction.
- SketchUp files: flat faces come in whole (no more lines across them from hidden edges or triangles), section planes
  go on a layer that is off, faces that reach a hole along a slit are rebuilt, and a window asks what to bring in.
- Sculpt brushes follow a pen's pressure on every tablet: with Windows Ink, and now without it (Wintab), as many tablets
  are set. Move, Elastic Move, Move Topological and Twist follow it too, and Snake Hook pulls a thinner horn with a lighter
  press. Pressure changes evenly along a fast stroke. New under Brush: *Pen softness*, and a bar that shows the pressure.
- An alpha picked in Sculpt is used by every brush. *One alpha for every brush* off gives each brush its own again.
- SelBoundary and SelVolumePipe can select what is not inside.
- SimplifyCrv joins pieces that carry straight on or follow one circle; UntrimAll keeps meeting faces joined.
- OffsetMultiple takes several curves; Rebuild, RebuildUV and FitSrf have OutputLayer.
- Bending commands (Twist, Bend, Taper, Flow ...) carry blocks along instead of stopping.
- Dimensions can be in yards or miles; degrees-minutes-seconds shows decimals of a second.
- QuadRemesh runs its faces along the form (Method=Even gives the old even ones).
- ZRemesher is new: only four-sided faces, in rows that run along the form, with sharp edges, creases and open rims
  kept. It is quicker on large meshes. New on its panel: Half, Same and Double, adaptive size, more or fewer faces
  where masked, polygroup borders, both sides alike, and guide lines drawn on the form.
- The DynaMesh and ZRemesher buttons on the right sculpt panel work again; they clashed with their headings.
- Rendered shows edges, black or in any colour and width, or each object's own. Smooth edges, seams, isocurves, mesh wires
  and naked (open) edges can each be shown or hidden, naked ones in a colour of their own, and round forms can have an
  outline. The controls are in the Display panel and under Options > Display modes, for every display mode.
- Rendered draws round forms smoothly: finer meshes made while you work, finer the closer you look, with the true
  shading of the surface. A view that stands still is evened out, so lines, highlights and shadow edges lose their steps.
  Shaded looks as it did.
- Scenes: a panel on the right, beside Layers and Materials, that keeps how the model looks under a name (the camera, hidden objects,
  layers, clipping planes, display mode, sun and construction plane), with a picture of each. Click one to go to it, put
  them in order, play them one after another. Named views and the scenes of SketchUp files are listed there too.
  Typed: `Scene Save`, `Restore`, `Update`, `Next`, `Previous`, `Play`, `Rename`, `Delete`.
- `ToolbarReset` and `Reset` put the panels on the right back as they were too, as they said they did.
- Cylinder and Cone can point any way (Direction); Divide by equal straight distances (Chord); FitSrf can keep the old surface.
- Length measures the part between two points (Part); MergeSrf says how far smoothing moved; OffsetSubD has FlipAll.
- About forty more commands show what they would make.
- CopyToLayer can take the layer of a clicked object; SubCrv has Copy; CurveBoolean can make surfaces.
- FitCrv with tolerance 0 uses the file's; MakeHole has Direction=CPlane; Smooth can go by the construction plane's axes.
- FindText takes a regular expression (Regex); curves through points pass over repeated points.
- ExtrudeSrf has Direction, SetBasePoint and Solid=No; ArrayHole can turn its grid (Angle).
- OneLayerOn, OneLayerOff and ChangeLayer can take the layer of a clicked object (FromObject).
- UntrimAll, UntrimHoles and UntrimBorder can keep the trim curves (KeepTrimObjects).
- Round solids take a Circumference or an Area for their base; Torus takes TubeDiameter and FixInnerDimension.
- Ellipse and Ellipsoid can mark their foci (MarkFoci); Parabola has Half and MarkFocus.
- Hyperbola has BothBranches and MarkFoci; Spiral has Pitch and ReverseTwist.
- SplitFace takes a cut drawn on a face (Draw), and side walls can be split.
- Patch can start from a surface (StartingSurface) and take more samples; Sweep2 says how far section ends were moved.
- Inset works on flat faces of solids and surfaces.
- The reason a size does not work is shown beside the cursor while you try it.
- Tapered extrusions: the distance can be dragged, with the result shown.
- Bevel, Inset, Slide, ExtrudeSubD, OffsetSubD and Bridge show the result and wait for Enter; Bridge has Straightness.
- FilletSrf and ChamferSrf work on a face of a polysurface or solid, which comes away as its own surface.
- Variable fillets take sizes part way along (Handles=0.5:3) and name the start and end before Enter.
- FlowAlongSrf goes by the corners clicked on the base and the target.
- Faces and edges of solids can be scaled one way more than another with the gumball.
- Sweep1 takes a rail of several pieces (ChainEdges) and can keep the angle to the rail's surface (AlignWithSurface).
- BooleanSplit says where a cut stops short.
- Insert with LayerStyle=Reference keeps an inserted file's layers locked under a layer of its own.
- Flow has Up, to choose which way stays up.
- QuadRemesh takes an edge length (EdgeLength) and shows the result before Enter.
- Divide by length can measure from the other end (Reverse); CloseCrv has Tolerance.
- Divide, Parabola, Hyperbola, Conic, Spiral and Catenary show their result before the last answer.
- Stretch, Maelstrom and Taper have Rigid. BooleanUnion has DeleteInput, ExtractSrf and MoveCrv have Copy,
  BoundingBox has CoordinateSystem and Cumulative, DupLayer takes sublayers along, ExtractControlPolygon
  gives the cage of a SubD.
- Polygon and Ellipse can stand up (Vertical) or face along a curve (AroundCurve); Rectangle and Plane have
  AroundCurve. Offset takes a surface edge and Trim cuts with surface edges. More commands have DeleteInput
  and OutputLayer.
- Ribbon has BothSides, Length has Units, Contour, Section and Intersect can group their output, Squish and
  Smash lay results side by side, Stitch can keep one side in place, and removing a knot or control point
  says how far the shape moved.
- Angle can take two lines or edges (TwoObjects), Boolean2Objects has InverseIntersection, and the centroid
  commands give a combined value.
- BooleanUnion has MergeCoplanarFaces, BoundingBox has Output, Shell has DeleteInput, and InsertEdge says
  when its row stops short.
- RoundHole can drill straight down the construction plane (Direction=CPlane) into a slanted face.
- SelSrf now selects balls and rings (one surface), and SelClosedPolysrf no longer does, as in Rhino.
- Added: `ExtractAnalysisMesh` with `Colours=Gaussian`, `Mean`, `MaxRadius` or `MinRadius` makes a copy painted by curvature.
- Added: `Mesh` has `Density` (0 coarse to 1 fine); Properties has a Hyperlink field.
- Added: with control points picked, `Move`, `Rotate`, `Scale`, `SetPt` and the other transforms act on those points.
- Added: `MatchSrf` shows the matched surface before it is made.
- Added: `PushPull` shows the result while you drag or type the distance. `WireCut` has `Depth` for a pocket.
- Added: `UnrollSrf` with `Curves=Yes` lays curves and points on the surfaces flat with them.
- Added: `FilletEdge` and `ChamferEdge` have `EachEdge` (a size for each pick) and `FaceEdges` (click a face for the edges
  round it).
- Added: `Trim` shows what each click will take away, and has `ApparentIntersections` for curves that only look as if they
  cross. `Extend` has `Several` (one length, many ends) and `Center` (grow an arc about a centre). `Fillet` and `Chamfer`
  have `ExtendOtherCurvesBy`.
- Added: soft creases on SubD objects: `Crease` has **Sharpness** (100 is a full crease, less is softer). A `.3dm` with
  soft creases is written as a Rhino 8 file, so older Rhino cannot open it.
- Added: `Loft`, `Sweep1`, `Sweep2` and `NetworkSrf` have **Match** (Tangency or Curvature): where a curve picked is the
  edge of a surface, the new surface blends into that surface.
- Added: display quality for curved surfaces: **Jagged**, **Normal**, **Smooth** or your own numbers, for the whole file
  (View, Display quality, or `DisplayQuality`) or one object (Properties, or `ObjectDisplayQuality`).

## 0.6.2 (28 Dec 2026)
- Sculpt: has its own tab and screen: brush families with new icons down the left, the brush and mesh tools along the
  top, and the sculpt panel on the whole right side. F and Shift+F drag the size and strength; Shift+W shows the faces.
  `SculptNewScreen` goes back to the screen before.
- Sculpt: hiding, polygroups, creases and more masking; walls, offsets, hole filling, weld, mirror and split.
- Sculpt: ten new brushes, falloff curves, auto-masks and saved brushes.
- Sculpt: whole-form tools (smooth, inflate, bend, twist and more), a move gizmo, a morph target, layers and projection.
- Sculpt: DynaMesh keeps sharp edges, creases and open rims exactly where they are, goes to resolution 4096, and closes
  holes only when *Close holes* is on. *Extra detail* adds smaller faces where they are needed.
- Sculpt: subdivision levels. Divide (Ctrl+D) adds one, D and Shift+D go up and down, and fine detail follows changes
  made on a lower level. *Keep the detail as levels* does the same after DynaMesh, ZRemesher and Decimate.
- Sculpt: offset keeps sharp edges sharp and always comes out watertight. Large meshes take about half the memory.
- Added (Windows): the BIM library has a panel in the BIM screen (Library...). Search it or open a category, choose an
  item and press Place: it goes into the project and a click in the view puts it down. Only that item goes in.
- Added: a **Push Pull** tab in Model 3D, a way of modelling like SketchUp's: one-key tools in the left panel, closed
  outlines become surfaces and closed faces solids, Push/Pull, Offset, Follow Me, typed sizes, locking snaps.
- Added: SketchUp `.skp` files open and import, rebuilt as surfaces, solids, true curves and round shapes, blocks,
  groups, layers, materials with their pictures, named views, clipping planes, guides and notes.
- Renamed: the program is now Design Studio (it was Shilpi). The programs are `design-studio`, `design-studio-cli` and
  `design-studio-mcp`. Updating or running the new setup takes over an installed Shilpi: settings, shortcuts, file
  types and AI app connections carry over, and drawings open as before. Scripts that call `shilpi-cli` need the new
  name, and a taskbar pin needs pinning again. Earlier entries below use the name of their time.
- Added (Windows): the BIM library's items are in BIM's own lists. Its wall, floor, door, window and other types and
  steel sections show in each tool's type list; its furniture shows in the furniture lists and the Place catalogue, and
  one comes into the project when picked. Library... is for download, update and removal.
- Added: a **Wrap** tab in Model 3D for mesh to STEP. Its settings stand in the left panel, which can be made wider or
  narrower: one button does it all, or five stages (mesh doctor, contours, patches, grids, surfaces) go one by one, each
  with its result beside it. It takes the place of the Reverse engineering window, with new icons in all styles.
- Changed: `AutoSurface` and `ConstructPatches` try several layouts and go on with the one that sits best on the mesh,
  and `AutoSurface` stays closer when no tolerance is given (about 0.5 mm for a part of 1.2 m).
- Changed: mesh to STEP (Reverse engineering window, `AutoSurface`, `ConstructPatches`, `FitSurfaces`) is rebuilt. Patches
  follow the edges and the flow of the form, one smooth skin is fitted over all of them, and patches that run on into
  each other are joined into few surfaces. There is no limit on patches or control points; the window shows the memory a
  mesh will take and warns when that is too much. While a first result is being bettered, "Use the best so far" takes it.
- Fixed: a file inserted as a block or as objects keeps its real size when its unit is not the model's.
- Added: `SplitFace` with `Isocurve` cuts one face along its own U or V lines through picked points.
- Added: `FilletSrf` and `ChamferSrf` with `Join=Yes` give one joined surface.
- Added: `FlowAlongSrf` with `ConstrainNormal=Yes` keeps heights square to the construction plane.
- Added: `FlowAlongSrf` with `Plane=Yes` draws a flat base by two corners.
- Added: `Insert` of a file has `IfNameTaken` (Rename, Replace, Keep) when a block already has its name.
- Added: `Trim` with `Line` cuts at a line drawn there and then.
- Added: `Patch` takes meshes, and `Tangent=Yes` leaves the surface edges picked tangent to their faces.
- Added: `Bridge` with `Join=No` makes the tunnel alone, and `Seam` turns it round.
- Added: `ChamferSrf` with `SecondDistance` gives the second surface its own distance.
- Added: `WireCut` with `Line` cuts along a line through two points, and `Keep all pieces=Pick` keeps the piece you point at.
- Added: `Sweep1` with `Point=Yes` brings the surface to a point at one end of the rail.
- Added: `UnrollSrf` with `Labels=Yes` numbers each edge and its flat copy alike.
- Added: `PushPull` with `Direction=Yes` goes along two picked points.
- Added: `Flow` with `Line` takes the base and target as two points each, and `Insert` with `PickScale` takes the
  scale from a picked point.
- Added: `Extend` with `Type=Arc` grows an arc to the point you give, and `Join=No` keeps the new piece separate;
  `ExtrudeCrvTapered` takes open curves and `FlipAngle`; `Dir` has `ReverseU`, `ReverseV` and `SwapUV`.

## 0.6.1 (27 Dec 2026)
- Fixed (Windows): in BIM mode every wall, slab and floor command answered "Unknown command". The 0.5.1 and 0.6.0
  setups left the BIM engine's modules out. Run this setup (or update) with the BIM box ticked.

## 0.6.0 (27 Dec 2026)
- Changed (Windows): there are two setups, one for Intel and AMD and one for Surface, and both carry BIM. Setting up
  or updating shows a box to leave BIM out; unticking it takes BIM off the PC, and running the setup again puts it
  back. BIM is no longer downloaded on its own.
- Added (Windows): the setups carry the reader for Revit files, so Open Revit works once BIM is in.
- Changed: the BIM library downloads from this version's release.
- Fixed: the update button stopped at files over 128 MB. Copies up to 0.5.1 cannot fetch 0.6.0 themselves:
  download the setup and run it once.
- Added: BIM mode opens Revit projects (`.rvt`): Open Revit in the BIM screen, File > Import, or `ImportRVT`
  for AI apps and `shilpi-cli`. The reader is BIMCraft's. Walls, floors, columns, doors and windows that the BIM
  engine recognises can be edited, pipes and ducts become MEP runs, and the rest comes in as shapes. Not yet tried
  on a real Revit file or PC.
- Added: nesting modes. **Ribbons** for long curved strips and **Surfaces** for large sheets with curved edges use a new
  search of our own; **General** is the search as before, and Automatic picks by the shapes. Choose on the Nesting
  screen, or with Mode in `-NEST`.
- Fixed: Holes=No in `-NEST` was kept but not followed.
- Changed: nesting packs tighter in the same time on jobs of many sheets (about 4 to 5% less sheet on made-up jobs of
  200 to 792 parts), and leaves a larger offcut on the last sheet.
- Changed: the tools stand in a ribbon with their names, in titled groups, with those that make things down the left
  side; its edge can be dragged. The 3D, BIM and drafting screens are alike. Options, Appearance has the classic
  toolbars. Letters are a little larger, and the command line takes one row.
- Changed: all icons are drawn anew. Options, Appearance has six styles for them.
- Added: clear, frosted and fluted glass as looks for the panels, under Options, Appearance.
- Added: icons grow under the mouse, and tabs and screens glide; it can be turned off in the same place.
- Fixed: the BIM screen showed a window with its own title bar inside Shilpi's window.
- Fixed: bending, twisting or tapering a hollow solid could close the program (it did on a Mac).
- Fixed: the node graph read a value that was already gone when a single item met a data tree.
- Fixed: 2D `TEXT` with a style of no set height read the style after it had been replaced.
- Fixed: `ExactSurface` read values that were already gone (it closed the Mac build), and the preview of `Rotate`
  no longer reads a remembered centre that is not there.
- Fixed, Mac: after connecting Claude, the app says to quit it with Command+Q, not from an icon beside the clock.
- Fixed, Mac: a large answer to an AI program is handed over without waiting on the small buffer macOS gives.
- Fixed: `Sweep1` with a section that stands off the rail no longer closes the program when the result has no open
  ends to cap.
- Added: Copy in one Shilpi window, Paste in another (through the system clipboard).
- Fixed: a distance (or <angle) typed while dragging objects holds the drag (it was lost).
- Fixed: _Line, -Loft, !Line and _Enter from Rhino macros are understood (they gave "Unknown command").
- Changed: Trim and Split of curves use the file's tolerance, so a cutter that misses by less still cuts.
- Added: PointsOn, EditPtOn and SolidPtOn with nothing picked ask for the objects (click, then Enter).
- Added: Insert can take a block's rotation from a picked point (PickRotation).
- Added: Slide can go a given Distance.
- Added: Trim has ExtendCuttingLines, so a straight cutter that stops short still cuts.
- Added: Extend ToObjects=Yes goes on end after end until Enter.
- Added: ShrinkWrap takes points and point clouds, offsets inwards (below 0), and picks an edge length from the size.
- Added: double-click a SubD edge to pick its whole loop, also while a command asks for edges.
- Fixed: MergeFaces, MergeCoplanarFace and MergeAllCoplanarFaces keep a SubD a SubD (they made surfaces of it).
- Added: 3DFace with Chain=Yes goes on face after face, all one mesh.
- Fixed: a SubD shown flat (SubDDisplayToggle) is still cut, joined and built from as its smooth surface.
- Fixed: in Bridge and ExtrudeSubD an open edge of a SubD or mesh can be clicked (the face beside it always won).
- Fixed: Bend, Twist, Taper and Flow follow the true curve (a long bent part was off by 0.4 mm and over 1 % of volume).
- Fixed: CageEdit says when a solid no longer closes. Boss on a curve inside a solid cuts a hole there.
- Fixed: Pipe with Cap=Round no longer depends on a boolean that can fail on tight bends.
- Fixed: OffsetCrvOnSrf keeps sharp corners sharp (it rounded them off).
- Fixed: NetworkSrf sorts curves that meet at a pole, and says when it fitted a surface instead of building a grid.
- Fixed: DraftAngleAnalysis measures from the construction plane (not world Z). It takes the two angles or one, and
  Direction=X, Y or Z. Zebra has Vertical, Thin, Thick or a number of stripes.
- Added: one print list for 2D, 3D and BIM sheets, joined into one PDF. Not yet tried on a real PC.
- Added: `MakeBimElement` makes any 3D object a BIM element that stays linked: simple walls, slabs, columns and
  beams are edited in BIM, other shapes in 3D. `BimBackground` shows chosen layers as a locked grey background in
  BIM. In the File menu, on the Home ribbon, and for AI apps and `shilpi-cli`. Not yet tried on a real PC.
- Added: BIM elements keep their names, classes, colours and floors in 3D. Not yet tried on a real PC.
- Added: `MakeFamily`, `EditFamily` and `PlaceFamily` make furniture, fixture, door and window families from 3D
  solids; doors and windows cut their walls. Not yet tried on a real PC.
- Added: an optional BIM library (types, pipe, sanitary and electrical parts, furniture models), got with
  Library... on the BIM screen.
- Added: 2D and BIM both ways. `LayersToBim` (and the Layers to BIM list on the drafting screen) makes walls,
  floors, columns and more from drawing layers, with a count first; leaving the BIM screen puts Lapin's real
  plan of each floor on a locked layer for the 2D screen. Not yet tried on a real PC.
- Fixed: `SendToLapin` no longer deletes your 3D originals or removes empty floors. Originals are hidden
  (Show brings them back), one Undo takes the send back on both sides, and a list says what became a real BIM
  element. Meshes and open surfaces are no longer sent. Not yet tried on a real PC.

## 0.5.1 (26 Dec 2026)
- AI apps and `shilpi-cli` work on the BIM model too, through the same tools: `bim.*` in scripts runs any Lapin command,
  also without a window. Not yet tried on a real PC.
- Changed: CurvatureGraph draws every curve to one scale, so curves can be compared; Scale= and Density= set it.
- Added: ShowEdges with objects selected shows only theirs.
- Added: Ctrl+Shift+drag picks the faces in the box (edges or vertices when faces are filtered off).
- BIM screen: with the BIM add-on (Lapin, free and open source) the whole of Lapin runs inside Shilpi on Windows.
  The BIM model is kept inside the `.ish` file and shows locked in 3D and as plan lines in 2D.
  `SendToLapin` turns walls, slabs and columns drawn in Shilpi into BIM elements. Not yet tried on a real PC.
- Shilpi's own file type is now `.ish`; `.akr` files still open.
- Added: Move, Rotate, Scale and other moves act on picked faces, edges and vertices of solids, meshes and SubD.
- Added: OffsetSrf can go through a picked point (ThroughPoint); ToSubD can crease where a mesh is unwelded
  (CreaseBy=Weld).
- Changed: UnrollSrf keeps the faces of a polysurface joined along their edges where the flat pieces do not overlap
  (Explode=Yes lays each face apart, as before).
- Added: BlendCrv matches Position, Tangency, Curvature or G3, chosen for each end (SecondEnd), and can Join.
- Added: Split cuts a surface along its isocurves through picked points (Isocurve), and has Shrink.
- Added: ArcBlend has Ratio and Join; FilletSrf and ChamferSrf have Trim=No and a preview.
- Added: Smooth works on meshes and SubD; Sweep1 and Sweep2 can rebuild or refit their curves; UnrollSrf says when the
  flat pieces differ in area; ReduceMesh has a preview.
- Added: Crease and RemoveCrease work on mesh edges; InsertEdge takes a Distance; ExtrudeMesh takes a Direction;
  mesh and SubD primitives take Diameter, BothSides or Center.
- Added: Loft and Sweep1 can keep seams and directions as drawn (Seams=AsDrawn), and Loft can turn one curve round
  (FlipCurve). ExtendSrf has Type and Merge; RebuildUV and WireCut have DeleteInput; ExtractIsocurve has ExtractAll
  and IgnoreTrims; Section has ExtendSection; WireCut takes edges as cutters.
- Changed: ExtendSrf carries the curvature on (Type=Smooth) unless Type=Line.
- Fixed: the first press of an option that starts at No did nothing in some commands.
- Added: previews in many more commands (holes, fillets and shells, control points, curve edits, mesh tools and
  more): what would be made or changed is drawn before the last answer.
## 0.5.0 (25 Dec 2026)
- Fixed (Windows): `Pipe` with a radius of zero or less crashed the program. The geometry kernel now reports such
  faults as errors in the Windows builds too, as it does on Linux.
- AI apps connect with one press: Shilpi finds Claude, Claude Code, ChatGPT and others on the computer and adds itself
  (`ConnectAI`, or the offer the first time). Nothing has to be copied.
- Several files with several AI chats: each chat keeps to its own file, in tabs or in several windows, and one answer to
  "may it connect?" counts everywhere. An AI opens a `.3dm` as a file of its own and can save it.
- File > New window; the Window menu lists the open files.
- Added: `MoveFace` from and to `Points`, with a preview; `ExtrudeCrv` has `Direction` and `SetBasePoint`.
- Fixed: measuring a distance along a mesh face could crash the program.
- Added: `Distance` gives angles and can answer in another unit (`Units`); `OffsetSubD` has `BothSides` and
  `DeleteInput`.
- Added: `Pipe` has `EndRadius` and `WallThickness` and a preview; `RailRevolve` takes Enter for an upright axis.
- Added: mesh booleans take surfaces and solids too; `Split` cuts curves at picked `Point`s; `Taper` has `Flat`
  and `Infinite`.
- Added: `SelectionMode` (Window, Crossing, InvertWindow, InvertCrossing) in `SelBox`, `SelVolumeSphere` and
  `SelVolumeObject`; `ChainContinuity` in `SelChain`.
- Changed: `MatchProperties` also copies material, mapping and hatch, and each kind can be switched off.
- Changed: the choices and numbers you give commands are kept when the program closes.
- Added: `RoundHole` drills several places in one run, and has `Diameter` and `DrillPointAngle`; `MakeHole` has
  `BothSides` and `DeleteInput`. Both show the result before you accept. Hole arrays say how many holes miss.
- Added: `Project` and `Pull` take points, and have `Loose`, `DeleteInput` and `OutputLayer`; `Project` goes onto
  meshes too.
- Added: `Rebuild` can keep the original (`DeleteInput=No`), takes a second count for surfaces (`PointCountV`)
  and reports the largest deviation.
- Added: `InterpCrvOnSrf` can close, and draws the real curve while you pick. `CrvSeam` moves several selected
  curves at once and has `Flip`.
- Added: `Sphere` through `4Point` or `FitPoints`; `Ellipsoid` by `Diameter`, `Corner` or `FromFoci`;
  `Pyramid` with `Circumscribed`, `Edge`, `Star` and `Solid=No`. All three show what they are making.
- Changed: `Trim` and `Split` go on past a pick or an object that is not crossed, and say how many.
- Changed: `BooleanDifference` gives parts cut clean apart as separate objects; `DeleteInput=No` keeps the originals.
- Added: `Revolve` takes Enter at the end of the axis (straight up) and a `StartAngle`.
- Changed: `Untrim` removes the trim whose edge you pick (`KeepTrimObjects` keeps it as a curve); a whole
  surface still loses every trim.
- Added, as in Rhino: `Box` takes the width as the height on Enter, and has `Vertical`, `EdgeMidpoint` and `Cube`;
  its base shows while the height is set.
- Added: `Cylinder`, `Cone`, `TruncatedCone`, `Tube` and `Torus` can stand `Vertical` or go `AroundCurve`, and
  show their base circle while its radius is set. `Tube` takes a second wall outside the first, its diameter,
  or a `WallThickness`.
- Changed: `TruncatedCone` asks the height before the top radius, as Rhino does (so a typed line is now
  `TruncatedCone centre radius height topradius`), and takes a `TopDiameter`.
- Added: one print and PDF engine for the 3D layouts and the 2D drawing. `PLOT` prints to a printer or plotter
  (Windows) as well as to PDF, with the printer's own paper sizes, custom sizes, driver settings, copies, calibration
  and a test sheet; cut marks and bleed; and AutoCAD `.ctb` plot styles, monochrome and grayscale.
- Added: sheet templates with a border and title block for any paper size, in 3D (`-SheetTemplate`) and in the drawing
  (`SHEETTEMPLATE`). Your own `.shtemplate` files are picked up from the templates folder.
- Added: previews in `Patch`, `RailRevolve`, `Drape`, `Fin`, `Ribbon`, `DevLoft` and the to-a-point, tapered and
  along-curve extrusions, `Spiral`, `Catenary` and `Parabola`.
- Changed: `Conic` takes start, end, then apex (`Apex` gives the old order), and its last pick is a point the curve passes
  through, or rho. `Hyperbola` takes centre, focus and end (`Hyperbola Vertex` is the old centre, vertex, end).
- Added: `Line` Perpendicular, Tangent, Normal, FourPoint and Extension; `InterpCrv` Degree, StartTangent and EndTangent;
  `Circle` Vertical, AroundCurve, FitPoints, Area, Orientation and Tangent; `Arc` Extension; `Helix` with a clicked start
  point, Vertical, Diameter, Pitch and a preview; previews for `Spiral`, `Catenary` and `Parabola`.
- Added: a number typed at a prompt with a usual value is offered again next time (scripts always get the usual value);
  `BooleanIntersection` takes two sets of objects.
- Changed: `Arc` now starts from the centre, then the start and the end or an angle, as in Rhino. `Arc ThroughPoint`
  takes the start, a point on the arc and the end (what `Arc` did before), and `Arc Direction` takes the direction
  before the end. Macros written for the old order need the word `ThroughPoint`.
- Changed: `Polyline` no longer asks "Close it" (Close at the prompt, or `Yes` after the points), and `Polygon` takes
  the number of sides as an option kept for next time.
- Added: `Polyline` and `Lines` have Close and Undo and show what is drawn; Esc keeps the lines and points already
  placed; `Arc` has Midpoint, Length and StartPoint; `Divide` takes its number at once and has Split, MarkEnds and
  GroupOutput.
- Options > View > Graphics: Automatic, Direct3D 12, Vulkan or OpenGL, from the next start. If the chosen one cannot
  start, another is used; one that took the program down while starting is passed over.
- Automatic uses Vulkan on GeForce RTX 50 cards: under Direct3D 12 a 5070 Ti showed flickering bars across the window.
- Fixed: `UnrollSrf` lays flat free-form surfaces that are developable (straight one way, not twisted); `Intersect`
  works with meshes; `SelBoundary` picks meshes; draft angle colours no longer depend on the side you look from;
  `DevLoft` says when its surface will not unroll truly; bending commands say when a solid no longer closes.
- Fixed, printing: gradient hatches print in their colours, and solid and gradient hatches drawn in the model are filled
  in layout details, not printed as outlines.
- Fixed, selecting, measuring and layers: `Length` measures the edge you click; copies to a layer and duplicated layers
  get groups of their own; a sublayer no longer blocks a top-level layer of the same name; paste brings a layer back
  under its own parent with its looks; `Isolate` keeps locked objects in view; `SelBoundary` Crossing finds long edges
  and large faces; `Volume` refuses a curve and says when an object is open; `ChangeLayer`, `CopyToLayer`,
  `SetGroupName` and `Dir` say what they did or could not do; `SelPrev` goes back one step after other Sel commands.
- Fixed, gumball: dragging the centre onto a snap keeps the height; Alt copies picked faces, edges and points; a turn
  drag goes past half a turn.
- Fixed, surfaces: extruding along a curve no longer turns the profile and keeps its holes; `Patch` takes Spans as spans
  and says when it could not trim; pipes mitre rail corners; `EdgeSrf`, `Fin` and `Ribbon` keep corners; `Heightfield`
  follows the construction plane; a `Plane` or `Rectangle` by 3Point can tilt; `SrfPt` ends at four corners; `Drape`
  is faster and meets meshes; `PlanarSrf` gives each region by itself; `Shell` keeps inside corners sharp; `ExtendSrf`
  refuses a trimmed surface; `SoftEditSrf` with FixEnds holds the edges of a single untrimmed surface; `MergeEdge` takes
  the edge picked.
- Fixed, mesh and SubD: `MultiPipe` joins curves that cross; `MeshBooleanSplit` leaves a mesh the cutter misses alone;
  `ReduceMesh` keeps texture coordinates and colours; faces with many sides are cut without folding over;
  `FillMeshHoles` leaves the outer border of an open sheet; `Bridge` and `Stitch` to another object take the symmetry
  off instead of mirroring it; `SubDSweep1` and `SubDSweep2` use each section where it stands; `PointsOn` shows and
  moves mesh vertices; a hidden vertex is not picked in shaded views; `Inset` refuses more than a face can take.
- Fixed, solids: `WireCut` can keep the other side (Invert); `MakeHole` refuses a depth that does not reach the object;
  `RoundHole` inside a curve leaves no slivers; holes in one flat surface can be moved, copied and arrayed; `PlaceHole`
  no longer mirrors the curve; `MoveFace` keeps face names and split faces and refuses a move that would leave a step;
  a click gives the distance of `MoveFace` and `PushPull`; shapes by two points at two heights have their full size;
  `Box` asks the height of a level Diagonal and counts it from the base; heights on a tilted base follow its axis; a
  `TruncatedCone` with two equal radii works; `Boss` refuses a curve inside the solid; `MoveEdge` keeps holes in flat
  faces and refuses to tilt one; a wrong radius is asked for again at once.
- Changed, settings: what a typed or clicked command makes is no longer left selected (scripts keep it). `SnapSize` is
  the grid snap spacing and `SetSnap` turns grid snap on or off; how near snaps reach is in Options. `SelectionFilterNone`
  clears the filter.
- Fixed, settings: Record History pressed during a command records that command instead of typing into it; Ctrl+Z inside
  a command never writes "undo" as text; selecting, view, clipboard and construction plane keys, menus and buttons no
  longer end the running command; history survives a change of layer, name or colour, a move of a result together with
  its parents, and an update that fails for the moment, and takes in extra results; moved distances show the file's unit.
- Changed: `Split` asks for the objects to split first, then the cutting objects, and `MatchCrvDir` for the reference
  first (macros and scripts that used the old order need swapping). `CreateUVCrv` and `ApplyCrv` work at the surface's
  real size instead of raw (u, v) numbers. `SubCrv` on a closed curve keeps the part from the first point to the second.
  `ExtractPt` gives control points. `Silhouette` and `MeshOutline` follow the view.
- Fixed, curves: a shape that fails at its last point asks for that point again; `SoftEditCrv` keeps control points and
  corners; `Section`, `SectionZ` and `Contour` skip what the plane misses and give each loop as a curve; `CloseCrv` goes
  on past closed curves and `MoveEnd` moves the last piece's end; `ApplyCrv` and `OffsetNormal` keep corners; `Divide`
  by length, `HandleCurve`, the `Points` preview and a click at `Conic`'s rho.
- Fixed, transforms: Taper takes clicked radii from the axis and keeps a text's or dimension's data; two clicks at the
  angle prompt of FoldFace and SoftTransform give an angle; Array and ArrayLinear in Fill mode, and ArrayPolar with
  StepAngle, stay right when the number is changed at the last prompt; MoveUVN takes curves; a bent solid that no
  longer closes comes out as surfaces, not as a solid.
- Fixed, lost work: Flow, Twist, Bend, Taper, Stretch and CageEdit keep every body of an object and a hollow solid its
  cavity; ConnectSrf, ShrinkTrimmedSrfToEdge and SetSurfaceTangent keep the other faces of a polysurface; Cap keeps every
  body; CurveBoolean with DeleteInput=Used takes only the stretches that became the outline; edits of a mesh keep its
  texture coordinates, colours and sharp edges. SetSurfaceTangent now refuses an edge that joins two faces.
- Dimensions follow what they were placed on: a corner, an edge, a centre, or the angle between two lines, without
  Record History, in the same undo step, and after saving as .3dm too. `DimensionsFollow` and Options > General switch
  it off for new ones. Hatches follow their outline in the same way. A copy follows the copied object.
- Fields: page number and page name are those of the page the text lies on; sums, functions and units inside a field;
  DetailScale, PaperName, page sizes, blocks and more; `InsertField` and a list in Properties to pick from. What is not
  known shows as #### (before: ????), and so does an area or length whose object was deleted.
- A dimension on a page follows the scale of its detail. ChangeSpace keeps the size letters have on paper.
- Words in one text can be bold, italic or underlined, with stacked figures (`<b> <i> <u> [[1/2]]`), to and from .3dm.
  Dimensions can stack their fractions; second units show the tolerance; leaders point at the first or last line.
- Letters read the right way from behind, or always face you if you choose so.
- Points on (F10) for text, dimensions, leaders and hatches: drag a point, the line, the text or a corner. Text on a page is
  edited by double-click.
- Hatches: linear and radial gradients (also read from and written to .3dm), a drawn outline, `MatchHatch`,
  `RenameHatchPattern`, `DeleteHatchPattern`. `HatchEdit` changes only what you change. Patterns that begin with a gap are right.
- The scale letters get in a large model no longer overrides the style's; plain text gets it as well.
- `UpdateAnnotationStyle` and `SaveAnnotationStyle` make a style from one text or dimension. `Text` and `TextObject` take a
  rotation, `RevCloud` a number of arcs, `FindText` whole words. A misspelt style name is an error, not a new style.
- Fixed: words and settings given by hand to a dimension with history were lost when it was remade; dots from Rhino came in
  almost too small to read; notes pasted into another file measured whatever had the same number there.
- Layouts and printing: title blocks (`AddTitleBlock`, `LayoutUserText`, CSV), projected details
  (`FromDetail`), views to details and back, scales in feet and inches, SVG, PNG and JPG pages, a
  file for every layout, black only, notes on the paper and saved print settings. Fixed: blocks on
  pages printed without their texts, imported pages showed the wrong block or scale, drawing sheets
  came out wrong outside mm, shaded prints showed the selection, locked details could be rescaled,
  page numbers were those of the open page, and dimensions lost their detail's scale. The 2D plot
  scale is true in any unit.
- Materials: nothing gets lost any more. Deleting unused materials keeps those in blocks, on empty layers, on the ground and in blends;
  deleting one keeps the panorama; deleting and merging reach the parts of blocks. A material for an object leaves its single faces' own
  (before, it wiped them). `SynchronizeRenderColors` changes the colour only. A change of type keeps what fits and names what it drops.
- Texture sizes are true millimetres in files of any unit. Files from before keep the look of sizes you set; untouched library materials
  in files not in mm show at their real size now.
- New: decals, two-sided and blended materials, materials by parent for blocks, tinted reflections and sheen, light inside, brushed
  highlights, clearness of its own, picture adjustments and colour mask, materials from a set of pictures, your own library, TIFF, HDR,
  EXR and DDS pictures, `RefreshAllTextures` that reads changed files, `ReplacePicture`.
- Texture mapping and `Unwrap` work on meshes; several parts on one picture; meshes as the source of a custom mapping. UV editor: single points,
  pins, relax, exact values, link to the model, PNG outline.
- .3dm: unwrapped and custom mappings from Rhino, normal maps, cut-outs, by parent, decals, world textures, face materials on SubD; changes made in
  Rhino win.
- Finished pictures: normal maps lean the right way; box, cylinder and ball mappings along the normal look as they do in the views.

## 0.4.0 (25 Dec 2026)
- 2D: DWG saving fixes, older CAD (SHX) fonts, mixed formatting inside one text, real tables
  (TABLEOBJECTS, off), more script and command line checks. PURGE keeps what only sheets use.
- Nesting: the importer's Cut, Attach and Ignore lists stay open.
- AI and command line: headless slots in shilpi-mcp, shilpi-cli serve and batch.
- Picking, previews and options on Trim, Extend, Loft, Sweep, Flow, Twist, Bend and offsets.
- Mac build files (not part of the Windows download).
- Esc cancels a long command, import or file open and puts the model back as it was before it. The
  window keeps answering meanwhile and says what it is doing. Where the geometry kernel cannot be
  stopped, Shift+Esc starts Shilpi again with the model as it was.
- A fault keeps a copy of unsaved work before the program closes; unsaved work is also copied soon
  after each change, not only every 10 minutes.
- Previews that are slow to work out no longer run again while nothing changes.
- Fixed: the safety copies of other open models held the model on screen instead of their own.
- Options follows Rhino's layout, with new pages and settings: Advanced, Alerter, Display Modes,
  General, the Modeling Aids pages (Snaps, Nudge, SmartTrack and Guides, Cursor ToolTips, Gumball),
  Mouse, Selection Menu, View, colours, alias import and export, and folders for material pictures.
- Gumball works as Rhino's: object and view alignment, cut and menu handles, Ctrl and Shift on
  every handle, typing while dragging, double-click to move it, GumballRelocate, settings.
- SmartTrack as Rhino's: Ctrl taps, tracking angles, typed distances along a line, smart
  tangents, parallels and more. CPlane takes all of Rhino's options; Auto CPlane works with
  curves and edges and can stick.
- Accurate modelling: formulas in typed numbers, spherical and surveyor coordinates, point
  filters, and one-time snaps (From, Between, Along, PerpFrom, TanFrom, OnCrv, OnSrf,
  Percent ...).
- Mesh doctor repair is several times faster on large meshes; MeshRepair a little faster.
- `InterpCrv` and `Curve`: live preview, AutoClose, PersistentClose, Close, Sharp, Undo, and Knots
  or Degree.
- `Offset`: Loose, Corner Smooth, Chamfer and None, Trim, Tolerance, OutputLayer; a flat curve is
  offset in its own plane.

- Picking acts on what you clicked: Trim, Extend, ExtendSrf, FilletSrf, ChamferSrf and ContinueCurve take
  the object under the cursor; BlendCrv, ArcBlend, Match, GCon, ArrayCrv and OrientCrvToEdge the end
  you click. Trim takes several clicks on one curve.
- While a command asks for objects, groups come whole and Ctrl takes objects off again. What was
  selected before keeps the order it was picked in.
- PointsOn, EditPtOn, InsertKnot and others work on polylines, rectangles and joined curves.
- Loft, Sweep1, ExtrudeCrv, Revolve, Pipe and PlanarSrf take surface edges; PlanarSrf joins loose lines.
- See the result before it is made: `Loft`, `Sweep1`, `Sweep2`, `Flow`, `FlowAlongSrf`, `Twist`, `Bend`
  and `OffsetSrf` show it, let every option be changed, and wait for Enter. A line that gives every
  answer still runs at once. Commands that ask for a number (`Revolve`, `FilletEdge`, `ChamferEdge`,
  `ExtrudeSrf`, `Circle`) show a preview too.
- `Loft`: Normal, Loose, Tight, Straight, Uniform; Closed; CapEnds (was "Closed solid"); Rebuild and
  Refit; surface edges; a point at an end.
- `Sweep1`: several sections, Freeform and Roadlike, closed sweeps, mitred corners.
- `Flow`: keeps true lengths unless Stretch=Yes (it always stretched before); starts from the ends that
  were clicked; Rigid, Reverse; right past the far end of a curved base. `FlowAlongSrf`: parts that hang
  over the base hang over the target; Rigid, turning and swapping.
- `Twist` and `Bend`: the angle can be shown with clicks; Infinite, Symmetric, LimitToSpine, Rigid.
- `OffsetSrf`: sharp corners by default, Round as an option; BothSides, Flip, DeleteInput; polysurfaces
  get even thickness.
## Next
- 2D: text shows its own mixed fonts, heights, colours, stacked fractions and lists, and SHX fonts are read when they are
  beside the drawing or in a drafting program on the computer.
- DWG: new and edited objects saved the way other programs expect them (start points, dimension settings, views, angles);
  multileaders and tables of a drawing stay what they are when moved; real tables with `TABLEOBJECTS`.
- `PURGE` keeps layers, blocks and styles that only a sheet uses.
- `shilpi-cli draft` takes typed 2D command lines; scripts can check outlines, gaps and leftovers; `-o` no longer writes over
  the file it came from without `--in-place`.

## 0.3.0 (24 Dec 2026)
- One-direction scaling keeps flat faces flat; drawn shapes stay what they were.
- Command options picked by underlined letter; Offset, Curve Boolean and the drawing shapes gained
  Rhino's options.
- Import of Rhino shortcuts and aliases; multi-step macros.
- 2D uses the 3D dimensions and styles; Hatch previews and edits live.
- Sculpt: brush wall, materials, mesh view, offset, thickness, cuts.
- Reverse engineering window with Auto values, no patch limit, up to 18 control points, stray points ignored.
- Sketch: copy at 1x or 2x, sharper "Sketch on view".
- Nesting screen and `NEST`.
- Setup has the update address built in.

## 0.2.0 (24 Dec 2026)
- Renamed from Akriti to **Shilpi**.
- 2D drawing and 3D model in one file; Rhino-like Properties panel; left toolbar follows the tab.
- Typed units, Space as Enter; command fixes after trying every command.
- AI: MCP, AI tab, `shilpi-cli` without a window.
- Sketch screen; Sculpt tab; Reverse (mesh to STEP); Windows setup and update check.

## 0.1.0 (22 to 23 Dec 2026)
- Core: document, persistent names, commands, node graph with data trees, Python.
- Model 3D with four views, gumball, construction planes, snaps; surfaces, solids, meshes, SubD.
- Draft 2D in the manner of GstarCAD with DWG and DXF.
- BIM basics and IFC export (then put on hold).
- Rhino-like keys and interface; layers and layouts; materials, mapping and rendering; Grasshopper link.
- Speed and size work: redraw only what changed, smaller download, large models.

The full history is in Git (`git log --first-parent main`).
