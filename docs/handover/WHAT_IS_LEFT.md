# Shilpi: handover, start here

Date: 25 Dec 2026. Code: main on https://github.com/namsambrave98-cpu/shilpi-releases at bb4e288 (plus this file).

## Done and in main
- Fixes for wrong or lost geometry (surfaces, solids, mesh, SubD, units, selection).
- Picking acts on what you click: object, curve ends, control points, groups, surface edges.
- Preview and options for Loft (styles), Sweep1 (several shapes), Flow, FlowAlongSrf, Twist, Bend, OffsetSrf.
- Annotations: dimensions and hatches follow objects, grips, text editing on pages, fields, mixed formatting, gradients.
- Layouts and printing: title blocks, projected details, SVG and picture export, one PDF per page, print fixes.
- Materials: no more lost materials, decals, blends, two-sided, mapping and Unwrap on meshes, more picture formats, .3dm.

## State
- Steps one to three passed all tests on Linux. The last push (annotations, layouts, materials joined) builds on Linux, but its tests were NOT run.
- Not released. No Windows copy of the current main, and never run on a real Windows PC.

## To continue in a new session
1. Clone the repository and read CLAUDE.md and docs/handover.
2. Build and test: cmake --preset linux-x64 && cmake --build --preset linux-x64 -j 4 && ctest --preset linux-x64. Fix any failures first.
3. Then fix the faults that can silently lose work (below).
4. Then what is left, in this order: transforms, curves, settings, solids, mesh and SubD, then the annotation, layout and material remainders.

## Fix first: can silently lose work
- Flow, Twist, Bend, Taper, Stretch, CageEdit keep only the first shell of an object.
- ConnectSrf, ShrinkTrimmedSrfToEdge, SetSurfaceTangent replace a polysurface with one face.
- Cap drops an object's other shells.
- CurveBoolean with DeleteInput=Used deletes whole curves.
- Mesh edits drop textures, colours and crisp edges.

## Also check
- Gradients print as a plain solid (hatching::shades is not yet used in layout_print.cpp).
- Saved files keep the full path of each picture, which can include a user name.
- Do not copy McNeel help text or art. Publishing a release needs the owner.

---

# Part 1: modelling, settings, gumball and snaps

# Modelling work left, against Rhino 8

Checked against the code at `bb4e288` (25 Dec 2026) by reading it, not by running it. Compare every item with Rhino before you change it.

**Marks**: [High] daily use or a wrong result, [Medium] regular use, [Low] rare. "now" says what already works; the rest of the line is what is left. "(not run)" means the fault rests on how the geometry kernel is known to behave, so try it first.

**Start here**: these can lose work.
- Bending commands keep only the first shell or solid of an object (Transforms).
- ConnectSrf, ShrinkTrimmedSrfToEdge and SetSurfaceTangent replace a polysurface by one face (Surfaces).
- Cap drops other shells of the same object (Surfaces: editing).
- CurveBoolean with DeleteInput=Used deletes whole curves (Curves: editing).
- Mesh edits lose textures, colours and crisp edges (Mesh and SubD).

New commands go in as described in CONTRIBUTING.md; `core/src/review_commands.cpp` is the pattern for options with a preview and a last look before Enter.

## Curves: creation

### Faults: wrong output or lost data

- A shape that fails at the last pick (three points in a line, say) ends the command and loses every pick; it should say why and ask for that point again [High] - core/src/commands.cpp, `execute`
- HandleCurve: with an odd number of points the last one is dropped without a word [Medium] - core/src/curve_commands.cpp
- Points: the preview joins the points with lines, though separate points are made [Medium] - app/src/app.cpp, `previewLines`
- Conic: a click at the rho prompt answers with a distance, which means nothing there and usually fails [Medium] - core/src/modelling_commands.cpp
- Divide by Length on a closed curve puts two points in one place when the length divides it exactly [Low] - core/src/modelling.cpp, `divideLength`

### High

- Line: BothSides, Vertical, Angled and Bisector exist; Tangent, Perpendicular, Normal, FourPoint and Extension are missing [High] - core/src/primitive_commands.cpp
- Lines: no Close and no visible Undo button (typing Undo works); all lines are lost on Esc [High] - core/src/modelling_commands.cpp
- Polyline: no Arc mode, no option buttons, and an extra "Close it" question on every run, so it needs Enter twice [High] - core/src/builtin_commands.cpp
- InterpCrv: StartTangent, EndTangent, Degree and SubDFriendly are missing [High] - core/src/primitive_commands.cpp
- InterpCrvOnSrf: no closing options, no Edit, and the preview is straight lines instead of the curve [High] - core/src/builtin_commands.cpp
- Arc: the default order is start, point on arc, end instead of centre, start, end, and Direction takes its picks the other way round, so macros draw another arc; Tangent, Tilted, Length, Midpoint, StartPoint, Extension and Deformable are missing [High] - core/src/builtin_commands.cpp
- Circle: Tangent, Vertical, AroundCurve, FitPoints, Orientation, Area and Deformable are missing [High] - core/src/builtin_commands.cpp
- Polygon: the number of sides is asked last and not remembered; no Vertical, AroundCurve, Edge Flip or automatic star radius [High] - core/src/primitive_commands.cpp
- Helix: no Pitch, Vertical, AroundCurve or Diameter, no preview, and its start point cannot be placed [High] - core/src/modelling_commands.cpp
- Divide: a number cannot be typed straight after picking; EqualChordLength, Split, MarkEnds, GroupOutput, measuring from the other end and a preview are missing [High] - core/src/modelling_commands.cpp
- ArcBlend: takes the ends you click now, but nothing can be adjusted (ratio, AlternateSolution, RadiusDifference, Trim, Join) and there is no preview [High] - core/src/modelling_commands.cpp
- Commands with a fixed list of questions (Polyline, Lines, Points, Helix, Spiral, Catenary, Parabola, Hyperbola, Conic, ArcBlend, Divide, HandleCurve, CurveThrough...) have no options at the prompt, no preview of the result and no memory of the last value; move them to `CommandDef::next` and `preview` as in review_commands.cpp [High] - core/src/modelling_commands.cpp
- Pick order that differs from Rhino makes other shapes without an error: Arc, Conic (apex before end), Hyperbola (vertex instead of focus), Parabola3Pt [High] - core/src/modelling_commands.cpp

### Medium

- Curve: SubDFriendly is missing [Medium] - core/src/primitive_commands.cpp
- Rectangle: EdgeMidpoint, AroundCurve and conic corners are missing; 3Point stays level, so a tilted rectangle cannot be drawn [Medium] - core/src/primitive_commands.cpp, `rectangleOf`
- HandleCurve: preview shows points and handles, not the curve; no kink and no closing options [Medium] - core/src/curve_commands.cpp
- Sketch: one stroke a run, no Undo inside it, no click-to-sketch; not in the core, so scripts cannot use it [Medium] - app/src/window_commands.cpp
- Ellipse: Vertical, AroundCurve, MarkFoci as an option and Deformable are missing [Medium] - core/src/primitive_commands.cpp
- Parabola: only vertex, focus, end; no Focus way, Half, MarkFocus or preview [Medium] - core/src/modelling_commands.cpp
- Hyperbola: FromCoefficient, FromFoci, FromVertex, MarkFoci, BothBranches, ShowAsymptotes and a preview are missing [Medium] - core/src/modelling_commands.cpp
- Conic: curvature cannot be picked; Tangent, Perpendicular and a preview are missing [Medium] - core/src/modelling_commands.cpp
- Spiral: Pitch, Vertical, AroundCurve, Diameter, Flat, ReverseTwist, the start point and a preview are missing [Medium] - core/src/modelling_commands.cpp
- Catenary: only by sag; through a point, Length, Parameter, Apex height, axis direction and a preview are missing [Medium] - core/src/modelling_commands.cpp
- Points: nothing is made until Enter, and Esc loses them [Medium] - core/src/modelling_commands.cpp
- CurveThroughPt and CurveThroughPolyline: Degree, CurveType, Knots and DeleteInput are missing; repeated points are not removed [Medium] - core/src/everyday_commands.cpp
- TweenCurves: Refit, OutputLayer and clicking an end to flip are missing [Medium] - core/src/curve_commands.cpp
- AroundCurve and Vertical are missing on circles, ellipses, polygons, helices and spirals; one shared piece would serve all [Medium] - core/src/primitive_commands.cpp
- Numbers go back to fixed defaults each run in the older commands; Circle offers none [Medium] - core/src/commands.cpp
- Menus and toolbar flyouts do not list the ways to draw: Circle, Ellipse, Rectangle and Polygon have empty flyouts [Medium] - app/src/toolbars.cpp, app/src/shell.cpp

### Low

- LineThroughPt, Parabola3Pt, PointGrid, PointCloud, CurveThroughSrfControlPt, TextObject; default sizes ignore the file's unit

## Curves: editing

### Faults: wrong output or lost data

- CurveBoolean with DeleteInput=Used deletes the whole of every curve that took part, not only the part that became the result: the rest of each curve is lost [High] - core/src/modelling_commands.cpp
- SoftEditCrv replaces the curve by one through 48 to 1200 sampled points: its control points are lost and corners are smoothed [High] - core/src/curve_commands.cpp, `soft`
- Section and SectionZ: one object the plane does not reach cancels the results of all; Contour does the same [High] - core/src/builtin_commands.cpp; core/src/surfaces.cpp, `contour`
- Section and Contour of surfaces and solids: separate loops come out as one object, and later curve commands read only the first (meshes are right in Contour) [High] - core/src/geometry.cpp, `section`
- Silhouette and MeshOutline look along the construction plane normal, not the view, so in Perspective they always give the top outline [High] - core/src/builtin_commands.cpp; core/src/mesh_commands.cpp
- Split asks for the cutters first and then the objects; anything selected beforehand becomes the cutter, the reverse of Rhino [High] - core/src/builtin_commands.cpp
- CreateUVCrv and ApplyCrv work in raw surface parameters: a cylinder unrolls 6.28 wide whatever its size, so a pattern drawn to size cannot be applied [High] - core/src/surfaces.cpp
- ApplyCrv, OffsetCrvOnSrf and OffsetNormal sample a fixed number of points (80, 60, 32 to 400) and fit one smooth curve: corners are rounded off [Medium] - core/src/surfaces.cpp; core/src/modelling.cpp; core/src/curve_commands.cpp
- CloseCrv: MoveEnd on a polyline or joined curve silently adds a line instead; one curve that is already closed cancels the run [Medium] - core/src/modelling.cpp
- MatchCrvDir asks in the opposite order to Rhino, so with a reference selected beforehand the wrong curve is reversed [Medium] - core/src/modelling_commands.cpp
- SubCrv on a closed curve cannot keep the part across the seam, and turns a joined curve into one NURBS curve [Medium] - core/src/everyday_commands.cpp
- ExtractPt gives only corner points; Rhino gives the control points [Medium] - core/src/everyday_commands.cpp
- Fillet, Chamfer and Connect with ExtendArcsBy=Arc extend a free-form curve by an arc of its end curvature, which is neither of Rhino's ways [Medium] - core/src/curve_chain.cpp
- Intersect: no path for meshes was found though its filter takes them; MeshIntersect works (not run) [Medium] - core/src/surfaces.cpp

### High

- Trim: acts on what you click now; nothing is cut on screen until the last Enter, one pick that is not crossed cancels all, and ApparentIntersections, ExtendCuttingLines, Line and Shift to extend are missing. Curves always cut along the construction plane normal [High] - core/src/builtin_commands.cpp
- Split: ApparentIntersections, Isocurve, Shrink and Point are missing; one object that is not crossed cancels the rest [High] - core/src/builtin_commands.cpp
- Fillet: ExtendOtherCurvesBy, a preview, surface edges and going on to the next pair are missing [High] - core/src/curve_commands.cpp
- BlendCrv: takes the ends you click now; continuity for each end (G0 to G4), draggable handles, preview, Trim, Join, Flip and Edit are missing. `Blend` is only another name for it [High] - core/src/modelling_commands.cpp
- Extend: acts on the curve under the cursor now; boundary objects first, several ends a run, Join modes, Arc by Center or ToPoint, Undo and edges are missing [High] - core/src/curve_commands.cpp
- Rebuild: the point count is exact and trims stay now; no window with the present counts, separate U and V, preview, largest deviation, DeleteInput, layer or master curve [High] - core/src/builtin_commands.cpp
- CrvSeam: works on joined curves now; one curve at a time, no arrows or seam points to drag, no Flip, Automatic or Natural. Needed before Loft and Sweep [High] - core/src/nurbs_edit_commands.cpp
- Project and Pull: points, meshes and SubD as targets, Loose, DeleteInput, OutputLayer, Direction and a preview are missing [High] - core/src/builtin_commands.cpp
- Section: ExtendSection, several lines a run, output as hatches, grouping and curves as input are missing [High] - core/src/builtin_commands.cpp
- ExtractIsocurve: the pick stays on the surface now; no moving preview, repeated picks, Toggle, ExtractAll or IgnoreTrims [High] - core/src/builtin_commands.cpp
- PointsOn, SolidPtOn and EditPtOn: joined curves work now; the commands ask for nothing when nothing is selected, and the control polygon cannot be clicked or double-clicked [High] - app/src/points_edit.cpp

### Medium

- Joined curves: HBar and FixedLengthCrvEdit still do not work piece by piece (not run) [Medium] - core/src/shaping_commands.cpp
- Offset: InCPlane, SubCrv and surface edges as input are missing [Medium] - core/src/primitive_commands.cpp
- OffsetMultiple: one curve and a typed signed number; no side click, several curves, corner choice or preview [Medium] - core/src/cleanup_commands.cpp
- OffsetCrvOnSrf: ThroughPoint, Flip, Number and a preview are missing [Medium] - core/src/modelling_commands.cpp
- Chamfer and Connect: ExtendOtherCurvesBy and a preview are missing [Medium] - core/src/curve_commands.cpp
- Join: one-by-one picking with Undo, JoinDisjointMeshes=No and joining a surface edge with a curve are missing [Medium] - core/src/nurbs_edit_commands.cpp
- FitCrv: tolerance 0 for the file's tolerance, AngleTolerance and OutputLayer are missing [Medium] - core/src/modelling_commands.cpp
- SimplifyCrv: does not merge neighbouring straight or round pieces or break a NURBS made of lines and arcs (common in imported DXF) [Medium] - core/src/cleanup_commands.cpp
- Match: takes the ends you click now; Merge, preview and square to a surface edge are missing [Medium] - core/src/nurbs_edit_commands.cpp
- CloseCrv: tolerance and a choice of line or moved end for each gap are missing [Medium] - core/src/modelling_commands.cpp
- CurveBoolean: Output=Surfaces and SimplifyCurves are missing [Medium] - core/src/modelling_commands.cpp
- InsertKnot: Midpoints does what Rhino calls Automatic; several knots a run, a typed parameter, Undo and an isocurve at the cursor are missing [Medium] - core/src/nurbs_edit_commands.cpp
- EndBulge: by a typed factor on curves only; no dragging, continuity for each end or surface edges [Medium] - core/src/nurbs_edit_commands.cpp
- HBar: one shot, curves only, no preview [Medium] - core/src/shaping_commands.cpp
- Convert: AngleTolerance, MinLength, MaxLength, SimplifyInput, DeleteInput and OutputLayer are missing [Medium] - core/src/curve_commands.cpp
- SubCrv and ExtractSubCrv: Copy, MarkEnds, FromMidpoint, typed length and picking segments are missing; `subcrv` cannot be typed inside other commands [Medium] - core/src/everyday_commands.cpp
- Dir: a text report; no arrows, U and V reverse, SwapUV or click to flip [Medium] - core/src/modelling_commands.cpp
- DupEdge: OutputLayer, mesh and SubD edges and picking loops are missing [Medium] - core/src/builtin_commands.cpp
- Intersect and IntersectTwoSets: OutputLayer is missing and the tolerance is fixed [Medium] - core/src/surfaces.cpp
- Contour: Range, preview, output as hatches, grouping and curves as input (points) are missing [Medium] - core/src/builtin_commands.cpp
- OutputLayer exists only in Offset, and DeleteInput is missing in Project, Pull, Convert and CurveThroughPolyline; add one shared set [Medium] - core/src/primitive_commands.cpp
- Surface edges are not taken as curves in Offset, OffsetMultiple, Fillet, Chamfer, Connect, Extend and as Trim cutters [Medium] - core/src/curve_commands.cpp
- Commands stop after one action where Rhino goes on: Extend, Fillet, InsertKnot, CSec, ExtractIsocurve [Medium] - core/src/curve_commands.cpp
- Split, Trim and Intersect use a fixed 1e-6 and FitCrv, Fair, SimplifyCrv and Convert fixed defaults, not the file's tolerance [Medium] - core/src/drafting.cpp

### Low

- OffsetNormal, FilletCorners, JoinCopy, RebuildCrvNonUniform, Fair, ChangeDegree (SubCrv), InsertEditPoint, InsertControlPoint, RemoveControlPoint, RemoveKnot, InsertKink, MakeUniformUV, Weight, MoveUVN, Smooth, FixedLengthCrvEdit, SoftMove, ConvertToBeziers, CrvDeviation, DupBorder, DupFaceBorder, DupMeshEdge, PointCloudSection, PointCloudContour, CSec, Crv2View, Bounce, Make2D (named views, grouping by object)

## Surfaces: creation

### Faults: wrong output or lost data

- ExtrudeSrfAlongCrv on a curved path uses only the outer border: holes in the surface are lost [High] - core/src/surfaces.cpp, `extrudeAlongCurve`
- ExtrudeCrvAlongCrv and ExtrudeSrfAlongCrv on a curved path hold the up direction but still turn the profile, which Rhino does not; a path that runs straight up has no valid frame (not run) [High] - core/src/surfaces.cpp, `extrudeAlongCurve`
- ConnectSrf takes a polysurface but works on one face and replaces the whole object by it: the other faces are lost [High] - core/src/surfaces.cpp, `connectSrf`; core/src/builtin_commands.cpp
- Patch passes Spans as the largest degree of the fill, not as spans, when Trim=Yes (not run) [High] - core/src/surfaces.cpp, `patch`
- Patch: Trim=Yes with a second closed curve, or when the fill fails, gives an untrimmed patch without saying so [High] - core/src/surfaces.cpp, `patch`
- Pipe: a rail with corners goes to the kernel's plain pipe, which is meant for smooth rails (not run); Cap=Round joins balls by a boolean that can fail on tight bends [High] - core/src/geometry.cpp, `pipe`
- EdgeSrf, Fin and Ribbon turn a joined curve with corners into one smooth curve, so the edge does not follow it; `nurbs::wholeCurve` is exact [High] - core/src/surfaces.cpp, `bspline`
- Heightfield always lies on world XY, whatever the construction plane [Medium] - core/src/surfaces.cpp, `heightfield`
- Plane 3Point keeps the side level with the construction plane, so a tilted plane cannot be made [Medium] - core/src/primitive_commands.cpp, `rectangleOf`
- SrfPt does not finish at the fourth corner; a fifth click makes the whole command fail [Medium] - core/src/builtin_commands.cpp
- Drape loads the whole model again for each of 1,600 samples, which is very slow, and may miss meshes (not run) [Medium] - core/src/surfaces.cpp, `drape`
- DevLoft gives a surface that is not developable without saying so where no exact ruling exists [Medium] - core/src/surfaces.cpp
- Fin: the rulings lean away from the normal on unevenly spaced curves, and the top edge loses corners [Medium] - core/src/surfaces.cpp, `fin`
- NetworkSrf splits the two directions by which curves touch the first one: wrong when that one touches a neighbour of its own direction (at a pole); it falls back to a looser fit silently [Medium] - core/src/surfaces.cpp, `networkSrf`
- PlanarSrf gives several separate regions as one object [Medium] - core/src/geometry.cpp, `planarSurface`

### High

- Loft: styles, Closed, Rebuild, Refit, edges, point ends and a preview exist now; seam editing, flipping one curve, start and end tangency, and Split at tangents are missing [High] - core/src/review_commands.cpp
- Sweep1: several sections, Freeform, Roadlike, closed and mitred now; Align with surface, point ends, chain edges, seam, global shape blending, rebuild and refit are missing [High] - core/src/review_commands.cpp
- Sweep2: preview and MaintainHeight now; tangency or curvature for each rail, closed sweep, slash lines, preserve ends, rebuild and refit, points, seam and chain edges are missing; it moves section ends to the rails without saying how far [High] - core/src/review_commands.cpp; core/src/nurbs_sweep.cpp
- NetworkSrf: position only at the edges; continuity, tolerances, manual sorting and a preview are missing [High] - core/src/surfaces.cpp; core/src/nurbs_network.cpp
- Patch: Stiffness, tangency, separate U and V, starting surface, sample spacing, meshes and point clouds, and a preview are missing [High] - core/src/surfaces.cpp
- ExtrudeCrv: goes square to the curve's own plane now; ToBoundary, SetBasePoint, SplitAtTangents and Direction as an option are missing [High] - core/src/builtin_commands.cpp
- ExtrudeCrvAlongCrv and ExtrudeSrfAlongCrv: Solid for closed curves, SubCurve, the end of the path that was picked, DeleteInput and a preview are missing [High] - core/src/builtin_commands.cpp
- ExtrudeCrvTapered and ExtrudeSrfTapered: open curves, corner styles, FlipAngle, drag for the distance and a preview are missing [High] - core/src/builtin_commands.cpp
- RailRevolve: exact now; Enter for the axis, ScaleHeight and a preview are missing [High] - core/src/builtin_commands.cpp
- Revolve: Enter at the end of the axis is refused; start angle and Deformable are missing [High] - core/src/builtin_commands.cpp
- Pipe: different radii along the curve, Thick, FitRail and ShapeBlending are missing [High] - core/src/builtin_commands.cpp
- No tangency or curvature match to neighbouring surfaces in Loft, Sweep1, Sweep2, NetworkSrf and Patch; nurbs_match.cpp and nurbs_blend.cpp could supply it [High] - core/src/nurbs_match.cpp
- No seam step for closed curves in Loft, Sweep1 and Sweep2 [High] - core/src/review_commands.cpp
- No preview in EdgeSrf, NetworkSrf, Patch, RailRevolve, Drape, Fin, Ribbon, DevLoft and the ToPoint, Tapered and AlongCrv extrusions [High] - core/src/builtin_commands.cpp

### Medium

- The file's tolerance is used by Loft and Sweep1 now; Sweep2, NetworkSrf and Patch still have fixed figures [Medium] - core/src/surfaces.cpp
- EdgeSrf: curves must meet within 0.1 % of the first one's size, and everything becomes degree 3 [Medium] - core/src/surfaces.cpp
- Plane: EdgeMidpoint, AroundCurve and Deformable are missing [Medium] - core/src/primitive_commands.cpp
- ExtrudeSrf: shown while dragging now; Direction, Solid=No, ToBoundary and SetBasePoint are missing, and it goes along the construction plane normal [Medium] - core/src/builtin_commands.cpp
- ExtrudeCrvToPoint and ExtrudeSrfToPoint: DeleteInput and a preview are missing [Medium] - core/src/builtin_commands.cpp
- DevLoft: ruling density, added rulings, untwist and a preview are missing [Medium] - core/src/surfaces.cpp
- Fin: heights at several places, Tangent direction and SetBasePoint are missing [Medium] - core/src/surfaces.cpp
- Ribbon: side by click, ThroughPoint, BothSides, corners and a preview are missing; the Offset command already has them [Medium] - core/src/surfaces.cpp
- Drape: Spacing, separate U and V, depth, a choice of objects and a preview are missing [Medium] - core/src/surfaces.cpp
- Heightfield: mesh or interpolated output, texture, colours, separate U and V and a dragged rectangle are missing [Medium] - core/src/surfaces.cpp
- CutPlane: one line a run; 3Point, CPlane and a preview are missing [Medium] - core/src/solid_edit_commands.cpp
- Slab is a building floor, not Rhino's wall from an offset curve; keep it as Floor and add Rhino's [Medium] - core/src/builtin_commands.cpp

### Low

- RibbonOffset, PlaneThroughPt, SrfPtGrid, SrfControlPtGrid, TweenSurfaces, Boss and Rib options, SubD output of extrusions and Revolve, CreaseSplitting

## Surfaces: editing

### Faults: wrong output or lost data

- ShrinkTrimmedSrfToEdge and SetSurfaceTangent on a polysurface keep one face and delete the others [High] - core/src/surfaces.cpp, `shrinkTrimmedSrfToEdge`, `setSurfaceTangent`; core/src/builtin_commands.cpp
- UnrollSrf refuses any NURBS surface, developable lofts included, saying it is curved two ways; it also unrolls each face apart [High] - core/src/surfaces.cpp, `unrollSrf`
- DraftAngleAnalysis turns the normal towards the viewer first and measures from world Z, so an open surface changes colour with the side you look from and an undercut can read as good draft [High] - render/src/shaders.hpp
- Shell uses rounded offsets, which matters at inward edges (OffsetSrf is sharp by default now) [High] - core/src/geometry.cpp, `shell`
- BlendEdge gives a plain round, not a curvature-continuous one, where blends meet or end on curved faces (it says so afterwards) [High] - core/src/modelling.cpp, `blendEdge`
- ExtendSrf turns a flipped surface back to its old side, and removes all trims without asking [Medium] - core/src/surfaces.cpp, `extendSrf`
- SoftEditSrf offers FixEnds but does not read it for surfaces: the edges move anyway [Medium] - core/src/curve_commands.cpp, `soft`
- MergeEdge ignores the edge you mean and merges the whole object; MergeAllEdges says it merges faces but does not [Medium] - core/src/surfaces.cpp
- FilletSrf and ChamferSrf sew at 0.0001 of the object's size: about 1 mm on a 10 m part [Medium] - core/src/surfaces.cpp, `filletSrf`
- Cap on an object made of several separate shells keeps the first solid it can close; the others are lost [Medium] - core/src/geometry.cpp, `cap`

### High

- FilletSrf and ChamferSrf: act on the surface under the cursor now; Trim=No, Split, Join, Extend, section types, two distances, a preview and faces of a polysurface are missing [High] - core/src/builtin_commands.cpp
- VariableFilletSrf, VariableChamferSrf and VariableBlendSrf: two sizes only; handles, rail types, a sign of which end is the start and a preview are missing [High] - core/src/solid_edit_commands.cpp
- MatchSrf: no live preview, MultipleMatches, OnSurface, Flip or own tolerances [High] - core/src/nurbs_edit_commands.cpp
- ExtendSrf: acts on the surface under the cursor now; edge picking, Type=Line, Merge=No, shrinking, keeping trims and a preview are missing [High] - core/src/builtin_commands.cpp
- OffsetSrf: Corner, BothSides, Flip, Solid, DeleteInput and a preview now; ThroughPoint, Loose, Tolerance and direction arrows are missing [High] - core/src/review_commands.cpp
- Trim and Split of surfaces: see Curves: editing; Split has no Isocurve or Shrink [High] - core/src/builtin_commands.cpp
- Untrim removes every trim; Rhino removes the one you pick, with AllSimilar and KeepTrimObjects [High] - core/src/builtin_commands.cpp
- RebuildUV: trims and counts are right now; one direction cannot be left as it is, and Type, DeleteInput, layer and degree for each direction are missing [High] - core/src/builtin_commands.cpp
- SetPt, Move, Rotate, Scale and Align do not work on picked control points; see Transforms [High] - app/src/points_edit.cpp
- CurvatureAnalysis is a screen estimate without sign that depends on zoom; Gaussian, Mean, Min and Max radius, range and AutoRange are missing [High] - render/src/shaders.hpp, app/src/points_edit.cpp
- DraftAngleAnalysis: three fixed colours at 3 degrees; two typed angles, a pull direction and draft curves are missing [High] - render/src/shaders.hpp
- Zebra: fixed horizontal bands; direction, size, colour and mesh density are missing [High] - render/src/shaders.hpp
- UnrollSrf: other developable surfaces, faces rejoined, curves carried along, Labels and an area warning are missing [High] - core/src/surfaces.cpp
- FilletEdge and ChamferEdge: a preview now; different radii in one run, handles, face edges, rail types and Edit are missing, and a click beside an edge takes the whole solid [High] - core/src/solid_edit_commands.cpp
- BlendEdge: one radius; handles, chains, rail types and a preview are missing [High] - core/src/modelling_commands.cpp
- BooleanIntersection takes exactly two objects; Rhino takes two sets [High] - core/src/builtin_commands.cpp
- BooleanDifference: a missed cutter is reported now; DeleteInput is missing and a result in several pieces stays one object [High] - core/src/builtin_commands.cpp
- BooleanSplit: open surfaces cut solids now; places where a boolean fails are not marked [High] - core/src/modelling_commands.cpp
- Remember the last number typed at a prompt; it always returns to a fixed 1, 5, 10 or 50 [High] - core/src/commands.cpp

### Medium

- BlendSrf: G3 and G4, Straighten, interior shapes, refine, manual seam, drag of handles, Trim and Join are missing [Medium] - core/src/nurbs_edit_commands.cpp
- MergeSrf: Roundness, Tolerance and going on are missing; Smooth does not say how far the shape moved [Medium] - core/src/nurbs_match.cpp
- VariableOffsetSrf: four typed corner distances, no handles or preview [Medium] - core/src/solid_edit_commands.cpp
- ConnectSrf: asks four questions instead of two picks and loses the trims of its inputs [Medium] - core/src/builtin_commands.cpp
- UntrimAll, UntrimBorder and UntrimHoles: KeepTrimObjects is missing; UntrimAll leaves the faces of a polysurface unjoined [Medium] - core/src/surfaces.cpp; core/src/solid_edit_commands.cpp; core/src/hole_commands.cpp
- ReplaceEdge only repairs an edge from its own curve; Rhino re-trims with a line, extended neighbours or a chosen curve [Medium] - core/src/builtin_commands.cpp
- FitSrf: checked and trimmed now; U and V degree, DeleteInput, layer and a report are missing [Medium] - core/src/builtin_commands.cpp
- InsertKnot, RemoveKnot, InsertControlPoint and RemoveControlPoint: one a run, no preview, no report of how far the shape moved [Medium] - core/src/nurbs_edit_commands.cpp
- MoveUVN: typed distances and tangent directions only; no panel, Scale, symmetry or smoothing [Medium] - core/src/nurbs_edit_commands.cpp
- Smooth: World, CPlane or Object axes, free borders, factors outside 0 to 1 and picked points are missing [Medium] - core/src/nurbs_edit_commands.cpp
- EndBulge does not take surface edges [Medium] - core/src/nurbs_edit_commands.cpp
- SoftEditSrf: separate U and V distance, FixEdges and a direction limit are missing [Medium] - core/src/curve_commands.cpp
- JoinEdge asks for objects and a gap instead of two edges, and closes every gap up to that size [Medium] - core/src/nurbs_edit_commands.cpp
- ExtractSrf: Copy and OutputLayer are missing [Medium] - core/src/builtin_commands.cpp
- EMap: one built-in sky; choice of picture and blending are missing [Medium] - render/src/shaders.hpp
- EdgeContinuity: a typed report; hair lines, colours, labels at the worst place and live update are missing [Medium] - core/src/nurbs_edit_commands.cpp
- Analysis displays apply to every object in every view; choosing objects, mesh density and a window are missing [Medium] - app/src/points_edit.cpp
- Squish and Smash: one surface, one method; deformation modes, material, seams, marks and carried curves are missing, and results lie on top of each other at the origin [Medium] - core/src/surfaces.cpp
- Shell: DeleteInput and EditThickness are missing [Medium] - core/src/solid_edit_commands.cpp
- BooleanUnion: DeleteInput and MergeCoplanarFaces=No are missing; when only some of the objects touch, the rest stay in the same object in pieces [Medium] - core/src/builtin_commands.cpp
- Boolean2Objects: results are chosen by a word, not by clicking through them; InverseIntersection is missing [Medium] - core/src/modelling_commands.cpp
- Many surface tools refuse a face of a polysurface: Rebuild, FilletSrf, Untrim, ExtendSrf [Medium] - core/src/builtin_commands.cpp

### Low

- SphereTangentToThreeSurfaces (Trim), ShrinkTrimmedSrf on planes and cylinders, ChangeDegree, InsertKink on surfaces, Weight slider, MergeAllEdges, RebuildEdges, DraftAnglePoint, UnrollSrfUV (only another name for UnrollSrf), SquishInfo, FlattenSrf, CreaseSplitting

## Transforms

### Faults: wrong output or lost data

- Bending any object with several solids or an inner cavity (Flow, FlowAlongSrf, Twist, Bend, Taper, Stretch, Maelstrom, CageEdit, Splop and OrientOnSrf with Rigid=No) returns only the first shell: a hollow solid loses its cavity and the other solids are deleted [High] - core/src/surfaces.cpp, end of `deform`
- A bent solid is sewn at a loose tolerance and wrapped as a solid even when it stays open; nothing checks it or tells the user [High] - core/src/surfaces.cpp, `deform`
- Bends use a fixed amount of detail (16 spans a face), never measured against the tolerance: too coarse on long parts, too heavy on simple ones, and flat faces become free-form [High] - core/src/surfaces.cpp, `deform`
- Taper: a clicked start or end distance is measured from the last click, not from the axis, so the ratio is wrong [High] - core/src/builtin_commands.cpp
- FoldFace and SoftTransform Rotate take a click at the angle prompt as a distance: clicking 250 mm away turns by 250 degrees [High] - core/src/shaping_commands.cpp, core/src/more_commands.cpp; use `measuring(..., Angle)`
- Array and ArrayLinear, Mode=Fill: changing the number at the last prompt keeps the old spacing, so the extent is no longer filled [Medium] - core/src/array_commands.cpp
- ArrayPolar with StepAngle: changing Items at the last prompt keeps the total angle, so the step you typed changes [Medium] - core/src/array_commands.cpp, `polar`
- MoveUVN refuses curves though its maths supports them [Medium] - core/src/nurbs_edit_commands.cpp
- Taper on a text, dimension or hatch bends its picture but not its data, so it may jump back; use `warpObjects` [Medium] - core/src/builtin_commands.cpp, `warpEach`
- Twist keeps the axis start and turns the end; Rhino's help says the opposite. Compare in Rhino before changing [Medium] - core/src/surfaces.cpp, `twistWarp`

### High

- Transform commands do not act on picked control points, faces, edges or mesh and SubD vertices (Move, Rotate, Scale, SetPt, Align, Distribute, Smooth, SoftMove, CageEdit); `changeParts` in app/src/soft_edit.cpp already applies any map to them [High] - app/src/points_edit.cpp, `pickedPointsCommand`
- Flow: Copy, Stretch, Rigid, Reverse and a preview now; Line, Local, TargetSurface, Roadlike and PreserveStructure are missing, and up is always the construction plane normal [High] - core/src/review_commands.cpp; core/src/flow.cpp
- FlowAlongSrf: Rigid, ReverseU, ReverseV, SwapUV, OtherSide and a preview now; it does not go by the corners you click, and Plane, ConstrainNormal, AutoAdjust and PreserveStructure are missing [High] - core/src/review_commands.cpp
- Taper: no preview, Flat, Infinite, Rigid or PreserveStructure; still a fixed list of questions [High] - core/src/builtin_commands.cpp
- ArraySrf: the up direction, Mode=Isocurve, a preview and changing the numbers before accepting are missing; first face of a polysurface only [High] - core/src/builtin_commands.cpp
- Smooth: see Surfaces: editing; no meshes, SubD or preview [High] - core/src/nurbs_edit_commands.cpp

### Medium

- Twist and Bend: PreserveStructure is missing; Twist does not blend in and out at the ends of its axis [Medium] - core/src/review_commands.cpp
- Blocks stop every bending command; Rhino moves them rigidly [Medium] - core/src/surfaces.cpp, `deform`
- Rigid is missing in Taper, Stretch and Maelstrom; RigidGroups has no option of its own [Medium] - core/src/transform_commands.cpp
- Scale1D by 0 on a solid or polysurface is refused; Rhino flattens it [Medium] - core/src/xform.cpp
- OrientOnSrf: Scale=Prompt and Rotation=Prompt are missing; Rigid=No is likely slow, as in Splop [Medium] - core/src/transform_commands.cpp
- OrientCrvToEdge: goes by the clicked end now; a curve already on the edge should keep its own angle [Medium] - core/src/transform_commands.cpp
- ProjectToCPlane turns a solid or polysurface into its edges only, and has no branch for blocks [Medium] - core/src/transform_commands.cpp
- ArrayCrv: starts at the clicked end now; with Basepoint the first copy is turned too (compare with Rhino) [Medium] - core/src/array_commands.cpp
- ArrayHole: directions are fixed to the construction plane [Medium] - core/src/hole_commands.cpp
- Stretch: Rigid and Length are missing; parts beside the cut lines can go slightly out of shape, as no knot is placed there [Medium] - core/src/transform_commands.cpp
- CageEdit: Region Other, Deformation, PreserveStructure, Rigid, control points as captives and blocks are missing [Medium] - core/src/cage.cpp
- SoftMove: several points, curves or surfaces, LinkAll and handles are missing [Medium] - core/src/transform_commands.cpp
- SoftTransform is a one-off command; Rhino's is a mode that carries neighbouring points along in drags and moves [Medium] - core/src/more_commands.cpp
- BoxEdit runs once; Rhino's stays open, with Uniform, steppers and more pivots [Medium] - core/src/transform_commands.cpp
- Nudge: plain arrows and world, view, UVN and polygon directions now; steps are still in mm in every file and there is no readout [Medium] - app/src/cursor_aids.cpp, app/src/options.cpp
- MoveCrv: End, Copy and a preview are missing [Medium] - core/src/object_commands.cpp

### Low

- Scale (last factor made by points), OrientOnCrv, RemapCPlane (named planes), Rotate3D, ArrayCrvOnSrf, ArrayHolePolar, Maelstrom, Cage, ExtractOriginalCaptives, NamedPosition, MoveHole, MoveUntrimmedEdge, MoveUntrimmedFace, SubCrv inside commands, RememberCopyOptions after a restart

## Command behaviour and settings

### Faults: wrong output or lost data

- The Record History pane during a command types "History Yes Yes" into it: at a text prompt the words become the text, elsewhere they are refused; Rhino uses that click to record the command in progress [High] - app/src/shell.cpp
- Ctrl+Z inside a command only takes back points in a list; at a text prompt the word "undo" is stored as the text [High] - app/src/keymap.cpp, `runShortcut`; core/src/commands.cpp
- Changing the layer or name of a result by command, or moving it together with its parents, breaks its history [High] - core/src/history.cpp, `afterCommand`
- Ctrl+Shift+drag deselects whole objects; Rhino picks faces, edges and points with it [High] - app/src/app.cpp
- Keys, menus and buttons for SelAll, CPlane Undo, Copy and others cancel the running command: only two hand-written lists pass (typed and keys, and they differ) [High] - app/src/keymap.cpp, `runShortcut`; app/src/app.cpp, `submitInput`
- Results stay selected after every command, so the next command takes them without asking; in Rhino new objects are not selected [High] - core/src/commands.cpp, `execute`
- If a history update fails once, the link is removed for good; if it gives more results than before, the extra ones are deleted [Medium] - core/src/history.cpp, `remake`
- Moved distances are labelled mm in files of any unit [Medium] - app/src/cursor_aids.cpp, app/src/app.cpp, app/src/points_edit.cpp
- SelectionFilterNone blocks every kind; Rhino's clears the filter [Medium] - app/src/window_commands.cpp
- SetSnap sets the grid spacing and SnapSize the object snap reach, the other way round from Rhino, so macros do the wrong thing [Medium] - app/src/keymap.cpp

### High

- Many commands still ask their settings one by one, with no preview and no look before Enter; review_commands.cpp shows the pattern to follow [High] - core/src/review_commands.cpp
- Choices are remembered only until the program closes, and never in commands with fixed questions [High] - core/src/commands.cpp, `rememberedOptions`
- SelChain takes whole curves that touch, all branches; surface edges, ChainContinuity, Direction, tolerances and use inside commands are missing [High] - core/src/selection_commands.cpp
- The file's tolerance reaches joins, Loft, Sweep1 and curve tools; Sweep2, NetworkSrf, Patch, Booleans, Trim and Split still use fixed figures [High] - core/src/geometry.cpp
- No mesh settings: display quality is fixed (jagged, smooth, custom and per object are missing) [High] - core/include/akriti/tessellate.hpp, render/src/viewport.cpp
- Preview: bent and rebuilt shapes are drawn as lines only, and the reason a preview fails shows only in the window of the review commands [High] - app/src/command_options.cpp

### Medium

- Typed `_Line`, `-Loft` and `!Line` give "Unknown command"; a pasted macro of several commands runs only when split by semicolons [Medium] - core/src/commands.cpp; app/src/options.cpp, `runMacro`; a translator is in app/src/rhino_keys.cpp
- Typed distances and angles while dragging an object are taken as commands [Medium] - app/src/app.cpp, `submitInput`
- No kind filters (crv, srf, edge) at an object prompt [Medium] - core/src/commands.cpp
- Grid snap spacing is in mm and one value for the program, not in the file's unit and per view; there is no page for grid lines [Medium] - app/src/options.cpp
- Angle tolerance is missing [Medium] - core/include/akriti/document.hpp
- Units: only mm, cm, m, inch and foot; no custom unit and no way to show fractions or feet and inches in 3D [Medium] - core/include/akriti/types.hpp
- Edges cannot be picked with a box, nor curve segments or one object of a group with Ctrl+Shift+click; no double-click for chains, loops or point rows [Medium] - app/src/app.cpp, app/src/cursor_aids.cpp
- The selection filter lacks blocks, hatches, lights, SubD, point clouds and control points, does not hold for SelAll, and F5 only switches it [Medium] - app/src/select_tools.cpp
- Record History cannot be on for one command only, has no child locking or warning, and copies made by paste or gumball lose it [Medium] - core/src/history.cpp

### Low

- spherical input in odd units, elevator in a second view, no suggestions for misspelt commands, longer snap names (Midpoint, Center), Alt to toggle Copy in a command, DragMode by UVN or polygon

## Solids

### Faults: wrong output or lost data

- WireCut with Keep all=No always keeps the largest piece; the larger part cannot be cut away [High] - core/src/solid_edit_commands.cpp
- MakeHole counts the depth from the curve: a curve above the part with a small depth cuts nothing and still reports success [High] - core/src/hole_commands.cpp; use `cutOrRefuse`
- RoundHole starts just above the surface, so on the inside of a curve slivers stay across the opening (not run) [High] - core/src/holes.cpp, `drillCylinder`
- Move, Copy, Rotate, Mirror and Array of holes refuse a hole in a single flat surface [High] - core/src/holes.cpp, `takeHole`
- MoveFace: when the kernel's offset fails it adds or cuts a straight bar instead, leaving a step on tapered solids without a message; it also merges other coplanar faces and drops face names [High] - core/src/modelling.cpp, `moveFace`
- MoveFace and PushPull: the distance cannot be clicked, as no starting point is set; clicks are ignored [High] - app/src/app.cpp, `commandWantsPoint`; core/src/commands.cpp
- Sphere, Cylinder and others by 2Point use only the part of the diameter that lies in the construction plane: two points at different heights give a shape that is too small [High] - core/src/primitive_commands.cpp, `baseOf`
- Box Diagonal between two corners on the construction plane fails instead of asking for the height [High] - core/src/primitive_commands.cpp
- Box: when the second corner snaps higher or lower, a clicked height is counted from there while the box starts at the first corner [High] - core/src/primitive_commands.cpp, `boxOf`
- Cylinder, Cone, TruncatedCone and Tube on a tilted 3Point base: the clicked height is measured along the construction plane normal, not along the shape (not run) [Medium] - core/src/primitive_commands.cpp
- TruncatedCone with equal base and top radius is probably refused by the kernel (not run) [Medium] - core/src/primitive_commands.cpp
- Something selected beforehand makes MoveFace, ExtractSrf and SplitFace end with "pick a face"; set `fresh` on their prompts [Medium] - core/src/modelling_commands.cpp; core/src/builtin_commands.cpp
- Boss: a curve inside the solid changes nothing and still reports success (Rhino cuts a hole); its direction is guessed from the middle of the object [Medium] - core/src/solid_edit_commands.cpp, `grown`
- MoveEdge, FoldFace and SolidPtOn may rebuild the border of a hole the wrong way round (not run) [Medium] - core/src/shaping_commands.cpp
- PlaceHole may place a lopsided profile mirrored, as the kernel chooses its plane direction (not run) [Medium] - core/src/holes.cpp
- Tube, Torus and others find a wrong size only at the end and lose every answer [Medium] - core/src/primitive_commands.cpp

### High

- Box: Cube, EdgeMidpoint, Vertical and Enter for height = width are missing [High] - core/src/primitive_commands.cpp
- Cylinder, Cone, TruncatedCone and Tube: no picture of the base circle while its radius is set, and Box no base rectangle: the preview needs the height [High] - core/src/primitive_commands.cpp
- DirectionConstraint (None, Vertical, AroundCurve) is missing in Cylinder, Cone, TruncatedCone, Tube, Pyramid and TruncatedPyramid [High] - core/src/primitive_commands.cpp
- TruncatedCone asks the top radius before the height, the other way round from Rhino; no Diameter for the top [High] - core/src/primitive_commands.cpp
- Tube: WallThickness, a diameter for the second wall and a second circle outside the first are missing [High] - core/src/primitive_commands.cpp
- Ellipsoid: Corner, Diameter, FromFoci, MarkFoci, AroundCurve, its direction and a preview are missing; the Ellipse steps could be reused [High] - core/src/modelling_commands.cpp
- Pyramid: Circumscribed, Edge, Star, turning the base, Solid=No and a preview are missing; the Polygon steps could be reused [High] - core/src/modelling_commands.cpp
- PushPull: keeps the rest of an open polysurface now; dragging, preview, Extend mode, regions, curved faces, Direction and SetBasePoint are missing [High] - core/src/solid_edit_commands.cpp
- MoveFace: from and to points, several faces, ToBoundary, DeleteBoundary and a preview are missing [High] - core/src/modelling_commands.cpp
- SplitFace: drawing the cut on the face, isocurves and Pull are missing; a side wall cannot be split by a curve on it [High] - core/src/builtin_commands.cpp
- WireCut: depth, second direction, Line, edges as cutters, Pick, AlongCurve, DeleteInput, Invert and choosing the piece are missing [High] - core/src/solid_edit_commands.cpp
- RoundHole: DrillPointAngle, Diameter, Direction, several holes a run and a preview are missing [High] - core/src/hole_commands.cpp
- MakeHole: Direction, DeleteInput, BothSides and a dragged depth are missing [High] - core/src/hole_commands.cpp
- All hole tools: no preview, one hole a run, no Undo inside them [High] - core/src/hole_commands.cpp
- ArrayHole: other directions, slanted grids, picking and a preview are missing; holes that fall off the part are skipped without a count [High] - core/src/hole_commands.cpp
- Sphere: Tangent, AroundCurve, 4Point and FitPoints are missing [High] - core/src/primitive_commands.cpp

### Medium

- Base circles: Tangent, AroundCurve, FitPoints, Circumference, Area, Orientation and Vertical are missing; `askBase` serves six tools [Medium] - core/src/primitive_commands.cpp
- Torus: Vertical, FixInnerDimension and tube diameter are missing [Medium] - core/src/primitive_commands.cpp
- TruncatedPyramid and Paraboloid: base options, picking by focus or end point, MarkFocus and a preview are missing [Medium] - core/src/everyday_commands.cpp
- Boss and Rib: preview, several curves, draft for Rib [Medium] - core/src/solid_edit_commands.cpp
- MoveEdge: direction constraints, several edges and a preview are missing [Medium] - core/src/shaping_commands.cpp
- FoldFace: Symmetrical, picking the angle and a preview are missing [Medium] - core/src/shaping_commands.cpp
- Inset takes meshes and SubD only, not solids or surfaces [Medium] - core/src/subd_commands.cpp
- PlaceHole and RevolvedHole: Flip, Undo, axis from the profile's ends and several holes a run are missing [Medium] - core/src/hole_commands.cpp
- ArrayHolePolar: no preview, and copies that miss are not reported [Medium] - core/src/hole_commands.cpp
- UntrimHoles: picking single holes, MaximumEdgeLength and KeepTrimObjects are missing [Medium] - core/src/hole_commands.cpp

### Low

- SphereTangentToThreeSurfaces, MoveUntrimmedFace, MoveUntrimmedEdge, SolidPtOn, MergeCoplanarFace (meshes and SubD), FillMeshHole (JoinMesh=No); the sphere's poles always follow world Z

## Mesh and SubD

### Faults: wrong output or lost data

- Editing a mesh with Inset, Bevel, Bridge, Fill, Slide, InsertEdge, ExtrudeSubD or the gumball's extrude dots loses its texture coordinates, colours and crisp (unwelded) edges [High] - core/src/subd_edit.cpp, `cageMesh`; app/src/soft_edit.cpp
- A SubD shown flat still is flat to snaps, booleans, cutting and rendering, and the switch adds an undo step (export, volume, area and meshing use the smooth form now) [High] - core/src/subd_commands.cpp, `SubDDisplayToggle`
- MultiPipe does not join curves that cross in the middle: only shared ends become joints [High] - core/src/subd_edit.cpp, `pipes`
- Bridge and ExtrudeSubD: open edges can hardly be clicked, as the face beside them wins, and never on meshes; typing #id.eN works [High] - core/src/subd_commands.cpp, app/src/app.cpp
- MeshBooleanSplit adds a copy of a mesh the cutter missed, so two lie in one place [Medium] - core/src/mesh_commands.cpp
- ReduceMesh throws texture coordinates and colours away without a word [Medium] - core/src/mesh_edit.cpp
- Faces with more than four sides are cut as a fan from one corner, so L-shaped ones overlap (Fill and other mesh edits); FillMeshHole has a proper way [Medium] - core/src/subd_edit.cpp, `cageMesh`
- FillMeshHoles also closes the outer border of an open sheet, though its comment says it should not [Medium] - core/src/mesh_edit_commands.cpp
- Bridge or Stitch from a symmetric SubD to another object may mirror or cut the second one (not run) [Medium] - core/src/subd_commands.cpp, `put`
- SubDSweep1 and SubDSweep2 put a section at the nearest division of the rail, not where it stands [Medium] - core/src/subd_commands.cpp
- PointsOn on a mesh says points are on, but none show [Medium] - core/src/surfaces.cpp, `hasControlPoints`; app/src/points_edit.cpp
- A vertex on the far side can be picked instead of the edge in front [Medium] - app/src/cursor_aids.cpp, `meshVertexAt`
- Inset by more than the face's size turns the face inside out [Low] - core/src/subd_edit.cpp

### High

- Loops, rings and boxes of faces, edges and vertices cannot be picked with double-click or drag, neither when idle nor inside commands [High] - app/src/app.cpp
- Bevel, Inset, Slide, ExtrudeSubD and OffsetSubD preview their default or measured value now; there is no dragging from the part and no last look before they run [High] - core/src/subd_commands.cpp
- Bridge, Stitch, ToSubD, QuadRemesh, SubDLoft, the SubD sweeps, MultiPipe, Mesh, ReduceMesh, OffsetMesh, ExtrudeMesh, Weld, mesh booleans and ShrinkWrap have no preview [High] - core/src/mesh_cmd.hpp, `flow`
- SubDCrease is on or off; soft creases (0 to 100 %) are missing in the data, the surface and the file format [High] - core/include/akriti/subd.hpp
- SubD and mesh primitives have one way each; Diagonal, Cube, 3Point, Center, Vertical, 2Point, Diameter, BothSides and sphere styles are missing [High] - core/src/mesh_commands.cpp
- 3DFace makes one mesh face and ends; SubD output, Append, Chain, FromEdge and a preview are missing [High] - core/src/mesh_commands.cpp
- ToSubD: control points or passing through cannot be chosen, creases come from a fixed 40 degree fold instead of weld state, and solids are always remeshed [High] - core/src/subd_commands.cpp
- Bridge: rows of open edges work now; Straightness, flip, seam, Join=No and a preview are missing [High] - core/src/subd_commands.cpp
- Inset: solids and surfaces, and a distance by two points [High] - core/src/subd_commands.cpp
- ExtrudeSubD and ExtrudeMesh: free direction, square to an open face, EdgeLoop and SetBasePoint are missing; ExtrudeMesh takes faces only with one direction [High] - core/src/subd_commands.cpp, core/src/mesh_edit_commands.cpp
- InsertEdge: absolute distance, Range, several edges, choosing the side and picking the place are missing; a loop stops silently at a face without four sides [High] - core/src/subd_commands.cpp
- Slide: vertices, absolute distance, Smoothness, Along and dragging are missing [High] - core/src/subd_commands.cpp
- Crease and RemoveCrease: mesh edges and single points are missing [High] - core/src/subd_commands.cpp
- MergeFaces and MergeCoplanarFace refuse meshes and turn a SubD into surfaces [High] - core/src/solid_edit_commands.cpp
- OffsetSubD: BothSides, FlipAll, DeleteInput and arrows are missing [High] - core/src/subd_commands.cpp
- QuadRemesh gives even quads that do not follow the form; a field-aligned method, edge length, adaptive size, symmetry, guide curves and a preview are missing [High] - core/src/mesh_quad.cpp
- Mesh: density slider and presets with a preview, minimum edge, aspect ratio, simple planes and SubD level are missing [High] - core/src/mesh_commands.cpp
- ShrinkWrap: points and point clouds, inward offset, filling of holes, optimisation, a sensible first size and a preview are missing [High] - core/src/mesh_wrap.cpp
- Mesh booleans take meshes only (Rhino also takes surfaces and solids) [High] - core/src/mesh_commands.cpp
- OffsetMesh: direction by picking, clicks to flip and a preview are missing [High] - core/src/mesh_edit_commands.cpp
- ReduceMesh: preview, locked points and planar only are missing [High] - core/src/mesh_edit_commands.cpp
- Move, Copy, Rotate and Scale do not take picked faces, edges or vertices; see Transforms [High] - core/src/transform_commands.cpp

### Medium

- SubD vertices are picked but no SubD command takes them [Medium] - app/src/cursor_aids.cpp
- Delete on a mesh edge or vertex leaves a hole; Rhino merges the faces around it [Medium] - app/src/app.cpp
- SubDLoft, SubDSweep1 and SubDSweep2: seams, creases at kinks, SubD edges with Join, Roadlike and a preview are missing [Medium] - core/src/subd_commands.cpp
- Revolve and ExtrudeCrv have no SubD output [Medium] - core/src/builtin_commands.cpp
- Bevel: proportional size, Straightness and KeepCreases are missing, and a large distance is cut down silently [Medium] - core/src/subd_edit.cpp
- Stitch always meets half way; first, second and vertices are missing [Medium] - core/src/subd_commands.cpp
- Fill: whole openings only, with one face; other fills and keeping the rim's creases are missing [Medium] - core/src/subd_commands.cpp
- SubDExpandEdges: Single, A-half, B-half and proportional sizes are missing [Medium] - core/src/subd_commands.cpp
- ToNURBS makes one surface for each face of the cage; packing and smoothness at irregular points are missing [Medium] - core/src/subd_commands.cpp
- ExtractControlPolygon refuses SubD and meshes [Medium] - core/src/curve_commands.cpp
- MeshPatch works flat to the construction plane, so steep shapes fold; a starting surface is missing [Medium] - core/src/mesh_commands.cpp
- MeshSplit and MeshTrim take no curves or plane, MeshTrim ends after one click, and nothing pulls a curve onto a mesh [Medium] - core/src/mesh_commands.cpp
- Mesh primitives: base methods are missing [Medium] - core/src/mesh_commands.cpp
- Weld and Unweld: ModifyNormals, highlight of the edges and loop picking are missing [Medium] - core/src/mesh_edit_commands.cpp
- MatchMeshEdge has only a distance; PickEdges, averaging and Join are missing [Medium] - core/src/mesh_edit_commands.cpp

### Low

- AutomaticSubDFromMesh, SubDivide, SubdivideMesh, InsertPoint, RepairSubD, Reflect, Radiate, RemoveCrease (corner marks), MeshToNURB, MeshFromPoints, MeshFromLines, SelSubDEdges, MeshIntersect, face selection by area or angle without highlight

## Selection, measuring, organising

### Faults: wrong output or lost data

- Length: a click on an edge is not taken; it measures the whole object and gives the sum of all its edges [High] - core/src/builtin_commands.cpp
- CopyToLayer, DupLayer and the Layers panel's copy keep the group names, so copies join the original's group [Medium] - core/src/cleanup_commands.cpp, core/src/layers.cpp
- New layers are found by short name at any depth: when `A::Walls` exists, a top-level Walls cannot be made and `-Layer New Walls` still says it was [Medium] - core/src/document.cpp, `addLayer`
- Paste finds layers by short name only: a sublayer can land under another parent, or come back without its parent, material, linetype and print width [Medium] - app/src/cursor_aids.cpp, `pasteFromClipboard`
- Isolate also hides locked objects; Rhino keeps them [Medium] - core/src/visibility_commands.cpp
- SelBoundary Crossing looks only at sample points, so a large face or long edge across the boundary can be missed [Medium] - core/src/selection_commands.cpp
- Volume takes open objects and curves without a warning [Medium] - core/src/builtin_commands.cpp
- A mistyped name in ChangeLayer or CopyToLayer silently makes a new layer [Medium] - core/src/builtin_commands.cpp
- Dir on a mesh or block does nothing and says nothing [Low] - core/src/modelling_commands.cpp
- SelPrev skips a step after Sel... commands [Low] - core/src/document.cpp
- SetGroupName with a name in use merges the two groups silently [Low] - core/src/selection_commands.cpp

### High

- SelBox, SelVolumeSphere and SelVolumeObject pick only what lies wholly inside; SelectionMode is missing, SelVolumePipe and SelBoundary have some of it [High] - core/src/selection_commands.cpp
- SelChain: see Command behaviour [High] - core/src/selection_commands.cpp
- Block and Insert: Embedded and linked, Reference layers, choice on name conflicts, picked scale and rotation, and units are missing [High] - core/src/block_commands.cpp
- Properties: units are right now; hyperlink, own mesh per object, display mode per view and By Parent colour are missing [High] - app/src/properties_panel.cpp
- MatchProperties copies everything at once; choosing what to match, material, mapping and hatch are missing [High] - core/src/cleanup_commands.cpp
- Distance and Length: Units, construction plane values and angles, part of a curve and use inside another command are missing [High] - core/src/builtin_commands.cpp
- Dir and ShowDir: arrows to click, U and V, colours and a window are missing [High] - core/src/modelling_commands.cpp, app/src/view_commands.cpp
- ShowEdges always covers the whole model; choosing objects, All, Next, Previous, Mark and zooming to one edge are missing [High] - app/src/points_edit.cpp
- CurvatureGraph: curves only, fixed 80 hairs, each curve scaled by itself, so two curves cannot be compared for G2; scale, density, surfaces and colours are missing [High] - app/src/points_edit.cpp
- Clipboard: units are converted now; objects cannot go to another window or to Rhino, and paste is always in place [High] - app/src/cursor_aids.cpp

### Medium

- OneLayerOff and OneLayerOn ask for a typed name; Rhino lets you click an object [Medium] - core/src/cleanup_commands.cpp
- ChangeLayer and CopyToLayer: a list with New and Select from object is missing; DupLayer leaves out sublayers [Medium] - core/src/builtin_commands.cpp
- SelColor, SelLayer, SelName, SelGroup and fonts take typed text only; lists are missing [Medium] - core/src/selection_commands.cpp
- SelVisible selects everything visible, not what is in front; SelLast means created, not changed [Medium] - core/src/selection_commands.cpp
- SelSrf and SelClosedPolysrf count a sphere or torus as a solid [Medium] - core/src/selection_commands.cpp
- Selection filter: see Command behaviour [Medium] - app/src/select_tools.cpp
- Hide, Show, Lock and Unlock: named sets are missing [Medium] - core/src/visibility_commands.cpp
- BlockEdit: set base point, remove an object and By Parent colour, linetype and print settings are missing (By Parent material works) [Medium] - core/src/block_commands.cpp, core/src/blocks.cpp
- Block manager: search, preview, nested tree, Duplicate, Export and changing a link are missing [Medium] - app/src/block_panel.cpp
- Angle by two objects, live Radius and Diameter, and the curvature circle are missing [Medium] - core/src/modelling_commands.cpp, core/src/everyday_commands.cpp
- AreaCentroid, VolumeCentroid and the moments work one object at a time; combined values, Units and world axes are missing [Medium] - core/src/everyday_commands.cpp
- BoundingBox: CPlane, Cumulative=No and a choice of output are missing [Medium] - core/src/builtin_commands.cpp
- What gives type and counts only; the Details window has the rest [Medium] - core/src/builtin_commands.cpp

### Low

- SelNone and Invert family details, control point selection, groups (names, AddToGroup by name, RemoveFromGroup Copy), Layers panel (copy path, F5), layer states import, Purge (pictures), Clash (next, previous), CutVolume, Undo list, CheckNewObjects, SelBadObjects

## Gumball, CPlane and snaps

### Faults: wrong output or lost data

- Gumball: dragging the centre onto a snap drops the height, so a part dragged to a higher corner lands level with the gumball [High] - app/src/gumball.cpp, `gumballUpdate`
- Gumball: Alt to copy is ignored on picked faces, edges and points [Medium] - app/src/gumball.cpp, `gumballApply`
- Gumball: a turn is folded into -180 to 180 degrees, so a full turn by dragging is impossible [Medium] - app/src/gumball.cpp

### High

- Gumball: faces and edges of solids can only be moved, turned and scaled evenly [High] - app/src/soft_edit.cpp, `changeParts`

### Medium

- Gumball: Ctrl on a scale handle does not extrude [Medium] - app/src/gumball.cpp
- Gumball: a scale handle cannot be snapped to the centre to flatten; the factor stops at 0.001 [Medium] - app/src/gumball.cpp
- Gumball: Shift does not extend the face when a face is extruded [Medium] - app/src/gumball.cpp, `extrudeSolidFaces`
- Gumball: a size can be typed on a scale handle; double-click moves the gumball instead of asking for the length [Medium] - app/src/gumball.cpp
- CPlane: all of Rhino's ways are there; there is no NamedCPlane panel and no import of named planes from another file [Medium] - app/src/extra_commands.cpp
- MPlane: only Attach, UseObjectPlane and Detach [Medium] - app/src/extra_commands.cpp
- Snaps: Cen of a flat face; Int with isocurves and mesh wires; Mid of dimension lines and smart points [Medium] - app/src/snaps.cpp
- Snaps: Point does not take control points, edit points or block insertion points [Medium] - app/src/snaps.cpp
- SmartTrack: the starting values for delay, number of points, ortho and tangents are our own choice; compare with Rhino [Medium] - core/include/akriti/tracking.hpp
- Previews of gumball drags are lines only [Medium] - app/src/gumball.cpp

### Low

- right-click to disable one snap (it now shows that snap alone), distance entered relative to world w (unclear in Rhino's help, not changed)


# Part 2: annotations

# Annotations: detail

Everything below was built and tested on Linux. The window was looked at in screenshots under Xvfb; no mouse was used,
so dragging points, the Letters / Field / Symbol menus and double-click on a page were never clicked. Nothing was run on
a real Windows PC, printed on a printer, or opened in Rhino itself.

## Bugs
- B1 done. B2 done. B3 done. B4 done. B5 done (sums, functions, units, text methods, .format; not IF or other code).
- B6 done. B7 done. B8 done (copy, paste, paste between units and files). B9 done (size; font and second text of a dot: not done).
- B10 done, for .pat and .3dm. B11 done, plain text too. B12 done (PointsOn shows grips instead).
- B13 done (`\\n` keeps the letters). B14 done. B15 done: shows ####. B16 done by the layouts agent, not here.
- B17 done. B18 done. B19 done.

## Cross-cutting gaps
- C1 done: ties to corner, edge, centre, crossing of two lines. Not: DimCreaseAngle; points on a free curve's curvature centre.
- C2 NOT done: one paper size in every detail. Needs the details' drawing and printing (layout files) to redraw a note at
  the detail's scale; annotation::resolve + drafting::build with ModelScale set to the detail's scale gives the note.
- C3 done (points of notes and hatches). Hatches with curved outlines have only gradient points.
- C4 done: bold, italic, underlined, stacked, capitals, symbols; not: font or colour or size per letters, superscript other than signs.
- C5 NOT done: letters still lie over solids in front of them (they are painted after the picture).
- C6 done (reads from behind; always faces you, letters only: frame lines and underlines stay in the plane).
- C7 done: double-click edits words on pages. No separate edit window; Properties has the tools.
- C8 done. C9 partly: Properties and the styles window say a font is not on this computer; no warning when a file opens.
- C10 done.

## Commands
- Done: DimArea and DimVolume of meshes; Text rotation; Dot preview; ConvertDots height; TextObject rotation, words and font kept,
  fields worked out; RevCloud Divide; FindText whole words, With=; MatchAnnotation keeps what belongs to one kind; leader text at
  the first or last line; a dimension across two details says it measures the paper; Hatch gradients, outline, MatchHatch,
  pattern rename, delete, choice on import; all missing fields; styles from a file button, style to match, new from note.
- Not done: FindText next one by one, regular expressions, zoom to the hit; Text Match option; list of layers in SetDimensionLayer;
  picking kinks of DimOrdinate; letter spacing and small caps; merged cells in Table; picture fills and angle picking for hatches;
  hatch patterns from a .3dm by command (they come with the file).
- HatchScale keeps its meaning (scale of chosen hatches); a document scale for hatch objects is NOT done, it belongs with C2.
- Scaling a hatch still scales its pattern, unlike Rhino. Left on purpose: blocks, ChangeSpace and units rely on it.

## Styles
- Done: stacked fractions and height, underline, line between when arrows are outside, tolerance in second units, faces view, reads from behind.
- Not done: arrow from a block, Thinner arrow (still read as Long), adjusted height shown, scale all sizes, match one style to another,
  own zero settings for second units, decimal places in degrees-minutes-seconds, yards and miles.

## Exchange
- .3dm: ties, hatch sources, gradients, outlines, dot sizes, mixed words and stacked figures go both ways.
- Not done: Make2D still drops notes seen askew; plain DXF from the 3D side still writes dimensions loose. The Draft screen ignores
  bold and italic of single words when a 3D note is opened there.

## For the lead when merging
- layout_print.cpp and other printing: a gradient prints as a plain solid fill until this is added where hatch backgrounds are filled:
  `for (auto& s : hatching::shades(fill)) fill s.at (4 points in the model) with s.colour`. That file belongs to the layouts agent.


# Part 3: layouts and printing

# Layouts: detail
Linux: all four ctest suites pass (core, link, gpu, python); command audit 937 cases, 0 failed.
Windows and Print windows looked at under a virtual display; buttons, dragging and file dialogs not clicked.

## Faults
- B1 page fields: belongs to annotations. Here only a small matching part (the text's own page is used; pages refresh after rename, move, copy, add, delete).
- B2 blocks on pages, B3 selection colour, B4 selected only / locked off, B5 imported blocks and looks, B6 units on import: done, tested.
- B7 sheets outside mm, B8 view to detail scale, B9 ExportPDF (sheets only; saying .pdf in Export writes layouts and sheets): done. B8's scale tested, the app command run once.
- B10 failed detail: prints as lines and says so. Done; a real graphics failure was not provoked.
- B11 moving several, B12 dimensions follow scale, B13 behind the eye, B14 lock, B15 other scripts, B16 file names and full disk, B18 date kept, B19 whole objects in front of the cut, B20 page limit and PDF unit: done. Full disk and Windows paths not tested.
- B17 2D plot scale: done in the window; no automated test.

## Features
- Done: title block and layout text (window, commands, CSV, .akr, .3dm), FromDetail, CopyDetailToViewport, CopyViewportToDetail as a new detail,
  scales (imperial, typed), Detail Center and Scale options, HideInOtherDetails, ChangeSpace copy, SVG/PNG/JPG and PDF per page, black only,
  other paper size, pattern scale, point and dot size, notes on paper, saved settings, page ranges, ViewCaptureToFile options, own groups of copied pages.
- Partly:
  - Layout: units in -Layout sizes; no page templates, no printer choice (printer name can be edited, the printer window decides).
  - Panel: number column, dragging; no sorting. Detail camera numbers: no two-point perspective, no reflected plan, no named views to details.
  - Rotated detail frame (19): refused with a message, not supported. Frames already turned in old files print upright as before.
  - PrintDisplay: colour choice added; no detail border, viewport or scope option.
  - PDF: no PDF/A, no font embedding, no author. Print: no background, grid, clipping frames; no hidden-line pattern settings.
- Not done: more display modes (X-Ray, Pen, Arctic ...), hidden/silhouette width settings, Shift+double-click, NestedClippingDrawing,
  one page system for 2D and 3D, 2D plot styles (CTB), PSETUPIN, VPLAYER, 2D sheet reorder. Each is a larger piece of its own.

## Cannot be tested here
Windows printing and drivers, a real PC, whether Rhino itself reads and writes layout text where we keep it in .3dm.



# Part 4: materials and textures

# Materials and textures (findings/11-materials.md): status

Already in main. Everything below marked Done has a test unless it says otherwise.
Tests: tests/test_looks.cpp (new), tests/test_render.cpp (two new cases). All four suites pass on Linux.
Never tried: a real Windows PC, a file opened and saved in Rhino itself (the .3dm tests imitate that with openNURBS), a real graphics card (software Vulkan only).

## Data loss
- B1-B4, B6 Done. "Who uses it" is one function now (materialsInUse), which also ends X1.
- B5 Done: only the colour changes; objects without a material give their layer one.

## Wrong output
- B7 Done: texture sizes are mm in every unit. Old files not in mm: sizes typed by hand keep their look, untouched library materials show at true size now. Ground height follows a change of unit.
- B8 Done (tested against the Rendered view, four turns).
- B9 Done: the path is kept with the picture (.akr and .3dm extras). RefreshAllTextures reads changed files; ReplacePicture is new. There is no automatic watching of files.
- B10, B11, B13, B14, B15 Done. B15 also fixed the net of a stretched box, whose plane parameters change.
- B12 Partly: 8 channels in views instead of 4; still two unwrapped or custom ones at most per object in views (finished pictures take all).
- B16 Not done: needs solid textures.
- X4: offset of a real-size Surface mapping is the same in both renderers now.

## .3dm
- B17, B18 Done: Rhino's unwrap and custom mappings come in as a custom mapping by the mesh kept in the file; ours come back exact, also when moved in Rhino or without a material.
- B19 Done: any changed value, texture placement, picture name or mapping makes Rhino's version win. Whether Rhino keeps our notes is not checked.
- B20, B21, B22, B23, B24, B26, B27, B28, B29 Done. Slots without a place here are named in the import report. B28 (SubD faces) has no test of its own.
- B25 Done: inverted, grey, mirrored and adjusted pictures are written as finished copies beside the originals. Bump: 1 mm = 100 % in Rhino, both ways (a guess at Rhino's scale; it was 0.5 mm).
- B30 Done where all faces of an object look the same way back; an object with both kinds is written as before.
- Blend goes out as a mean, two-sided as its front, with our own exact copy beside. Rhino's own Blend and Double Sided are read from its render contents: the reading of the mix amount is a guess and untested.
- Decals are written and read as openNURBS's own decals. Not checked in Rhino.

## Features
- 1 Panel: Done: material from a set of pictures, search in notes, filters used / shown by the selection, marks for the selection and for a missing picture, assign to the ground, picture file dropped on an object. Not done: list and tree, tags, multi-select, copy and paste between files, instancing, floating editor, zip.
- 2 Library: Done: own library folder. Not done: .rmtl, name-clash question.
- 3 Types: Blend and DoubleSided Done; colour mask Done. Not done: reflection colour of its own, kelvin list, more metal and gem presets.
- 4 Physical settings: Done: specular tint, sheen tint, opacity roughness, subsurface (a look, not true scattering), anisotropy with turn. Not done: textures for these, clearcoat bump, displacement, ambient occlusion, alpha as its own value.
- 5 Assigning: Done: by parent (MaterialByParent, Properties), message about faces and blocks that keep their own.
- 6 Texture types: picture formats Done (TIFF, HDR, EXR, DDS, GIF, PSD; not JPEG-in-TIFF, BigTIFF, tiled EXR). Not done: textures inside textures, solid textures, more pattern settings, cube maps, a Textures panel.
- 7 Texture settings: Done: filter off, mask, gamma, multiply, gain, saturation, hue, clamp (panel and SetTextureOption). Not done: linear, screen projection, lock.
- 8 Mapping: meshes Done; custom by mesh and along the normal Done; renumber Done; unwrap follows face names after an edit Done; MatchMapping to another shape Done.
- 9 Placing: not done (3-point, vertical, tangent and so on; preview while picking).
- 10 Widget: fit again, equal size, picture's shape Done (Properties and EditMapping). Not done: snaps and typing while dragging, locks, frame shown.
- 11 Unwrap: meshes, several objects on one picture, sharp angle and gap, warning about seams that do not open Done. Not done: AngleBased, symmetry, chain pick, seam ends shown.
- 12 UV editor: points, pins, relax, straighten, exact values, link to the model's faces, slot to show, PNG outline Done (core parts tested; the window only looked at on Linux). Not done: several objects, live unwrap, wires on the model.
- 13 ExtractUVMesh takes any object, channel and real size. Bake into one picture (with decals) not done.
- 14 Decals Done: flat, cylinder, ball, over the surface; order, side, transparency, sweep; views, finished pictures, .3dm. No widget in the view: placed by points or numbers.
- 15 Displacement, edge softening, thickening, curve piping, shut lining: not done.
- 16 Done but for gather and search.
- 17-19 Environments, ground and lights: only the panorama formats (HDR and EXR keep their true light in finished pictures) and the ground's unit.

## Behaviour that changes for people
- A material given to an object no longer clears its single faces' own; RemoveFaceMaterials does.
- Files not in mm: untouched library materials change size (to the true one).
- SynchronizeRenderColors no longer replaces materials.
- An imported Rhino object with world textures and no axes of its own keeps the world's axes, also for a wood laid on it later (GrainDirection turns it).
- SetMaterialTexture on roughness, metallic, opacity uses white and black.
- Files now hold the full path a picture was read from (as Rhino's do), so a shared .akr can show a folder or user name.

## Not done, and why
Section 15, textures inside textures, solid textures, textures for the extra physical slots, baking with decals, placing modes and several objects in the UV editor are each a
piece of work of their own; they were left out rather than half built. Nothing here needed hardware, a plug-in or a licence, but the .3dm rows need one trip through Rhino.
