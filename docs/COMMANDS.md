# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
| `Arc` | A | All | Arc through three points |
| `Area` |  | All | Surface area |
| `Array` |  | All | Copies in rows, columns and levels |
| `ArrayLinear` |  | All | Copies spaced along a direction |
| `ArrayPolar` |  | All | Copies rotated around a centre |
| `BlendSrf` |  | All | Smooth surface joining two surface edges, with handles for its shape |
| `BooleanDifference` | Difference, BD, Subtract | Model | Cut solids away from others |
| `BooleanIntersection` | Intersection, BI | Model | Keep only the shared volume of two solids |
| `BooleanUnion` | Union, BU | Model | Join solids into one |
| `BoundingBox` | BBox | All | Size of the box around objects |
| `Box` | B | Model | Box from two opposite corners, or corner plus height |
| `Cap` |  | Model | Fill flat openings to make a closed solid |
| `ChamferEdge` | Chamfer | Model | Bevel every edge of solids |
| `ChangeDegree` |  | All | Change the degree of curves or surfaces |
| `ChangeLayer` |  | All | Move objects to a layer |
| `Circle` | C | All | Circle by centre and radius on the construction plane |
| `Cone` |  | Model | Cone or truncated cone |
| `Copy` | Co, CP | All | Copy objects from one point to another |
| `CrvSeam` |  | All | Move the start of a closed curve (the shape stays) |
| `Curve` | Crv | All | Control-point NURBS curve |
| `Cylinder` | Cyl | Model | Cylinder standing on the construction plane |
| `Delete` | Del, Erase | All | Delete objects |
| `Distance` | Dist | All | Distance between two points |
| `EdgeContinuity` |  | All | Report gap, tangency and curvature along joined edges, or between two picked edges |
| `Ellipse` | El | All | Ellipse by centre and two radii |
| `EndBulge` |  | All | Make a curve leave its end faster or slower, keeping its direction and curvature there |
| `Explode` | X | All | Break polysurfaces into faces and polycurves into segments |
| `ExtrudeAlong` |  | Model | Extrude objects along a direction given by two points |
| `ExtrudeCrv` | Extrude, Ext | Model | Extrude curves straight along the construction plane normal |
| `FaceNames` |  | All | List the persistent face names of an object |
| `FilletCrv` | FilletCurve | All | Round every corner of a closed flat curve |
| `FilletEdge` | Fillet, FE | Model | Round edges of solids (all edges, or named edges) |
| `FlatProfile` | Flatten, LayFlat | Draft | Copy the largest flat face of each object onto the world XY plane |
| `GCon` |  | All | Report how two curves meet at their nearest ends: position, tangency, curvature |
| `IfcClass` | BimType | BIM | Give objects an IFC building element class |
| `InsertControlPoint` |  | All | Add a control point to a curve, or a row of them to a surface, where you pick |
| `InsertEditPoint` |  | All | Add an edit point to a curve or surface where you pick (the shape stays) |
| `InsertKink` |  | All | Put a kink-ready point in a curve: a full knot where you pick (the shape stays) |
| `InsertKnot` |  | All | Add a knot to a curve or surface where you pick (the shape stays) |
| `InterpCrv` | Interp | All | Smooth curve through points |
| `Join` | J | All | Join curves or surfaces that touch |
| `JoinEdge` |  | All | Join surfaces whose edges are further apart than the usual tolerance |
| `Layer` | La | All | Make a layer current, creating it if needed |
| `Length` | Len | All | Length of curves or edges |
| `Level` | Storey | BIM | Put objects on a building level |
| `Line` | L | All | Straight line between two points |
| `Loft` |  | Model | Surface through curves in the order picked |
| `Make2D` | M2D | Draft | Hidden-line 2D drawing of objects, laid on the construction plane |
| `MakeNonPeriodic` |  | All | Give closed smooth curves and surfaces a fixed start that can be kinked (the shape stays) |
| `MakePeriodic` |  | All | Make closed curves and surfaces smooth all the way round |
| `MakeUniform` |  | All | Give curves and surfaces evenly spaced knots, keeping their control points |
| `Match` |  | All | Change the end of a curve so it carries on from another curve or edge |
| `MatchSrf` |  | All | Change a surface near an untrimmed edge so it meets another surface's edge, or a chain of edges |
| `Material` |  | All | Set the material of objects |
| `MergeSrf` |  | All | Make two untrimmed surfaces that share an edge into one surface |
| `Mirror` | Mi | All | Mirror objects across a line on the construction plane |
| `Move` | M | All | Move objects from one point to another |
| `MoveUVN` |  | All | Move a surface's control point along the surface's own directions |
| `NetworkSrf` |  | All | Surface through a network of curves in two directions |
| `NonmanifoldMerge` |  | All | Join surfaces so that more than two may share an edge |
| `Offset` | O | All | Offset a flat curve; a negative distance goes the other way |
| `OffsetSrf` |  | Model | Offset surfaces or solids by a distance |
| `Pipe` |  | Model | Round solid pipe along a curve |
| `PlanarSrf` | PSrf | Model | Flat surface from closed flat curves; inner curves become holes |
| `Plane` |  | Model | Rectangular flat surface |
| `Point` | Pt | All | Place a point object |
| `Polygon` | Pol | All | Regular polygon |
| `Polyline` | PL, Pline | All | Connected straight segments |
| `ProjectToCPlane` | Project | Draft | Flatten copies of curves onto the construction plane |
| `Rectangle` | Rec, Rect | All | Rectangle by two corners on the construction plane |
| `Redo` |  | All | Redo the last undone change |
| `RemoveControlPoint` |  | All | Take out the control point (on a surface the row) nearest a point; the shape changes a little |
| `RemoveKnot` |  | All | Remove the knot of a curve or surface nearest a point |
| `RemoveMicroEdges` |  | All | Take edges and slivers of faces out that are too small to matter, and close up behind them |
| `RemoveMultiKnot` |  | All | Bring repeated knots down to one; where they are not a kink the shape stays |
| `Revolve` | Rev | Model | Revolve curves around an axis |
| `Rotate` | Ro | All | Rotate objects about a centre on the construction plane |
| `Scale` | Sc | All | Scale objects equally in all directions |
| `Scale1D` |  | All | Scale objects in one direction |
| `Schedule` | BOQ | All | Quantity schedule by class, level and material |
| `Section` | Contour1 | All | Section curves where a vertical plane through a line cuts objects |
| `SectionZ` | Level cut | All | Plan cut: section curves at a height above the construction plane |
| `SelAll` |  | All | Select every visible object |
| `SelNone` |  | All | Clear the selection |
| `SelNonManifold` |  | All | Select objects with an edge shared by more than two surfaces |
| `SetName` | Name | All | Name an object |
| `SetUserText` | UserText | All | Attach a key and value to objects (for schedules and product links) |
| `Shell` |  | Model | Hollow a solid with the given wall thickness; name faces to leave open |
| `Sphere` | Sph | Model | Sphere by centre and radius |
| `SplitByPlane` |  | Model | Cut objects into pieces with a vertical plane through a line |
| `SrfSeam` |  | All | Move the seam of a closed surface (the shape stays) |
| `Sweep1` |  | Model | Sweep a profile along one rail |
| `Torus` |  | Model | Ring torus |
| `Undo` | U | All | Undo the last change |
| `UnjoinEdge` |  | All | Let the surfaces on both sides of joined edges go |
| `Volume` | Vol | All | Volume of closed solids |
| `Weight` |  | All | Set the weight of control points: more than 1 pulls the shape closer |
| `What` | Info | All | Describe objects |
