# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
| `Arc` | A | All | Arc through three points |
| `Area` |  | All | Surface area |
| `Array` |  | All | Copies in rows, columns and levels |
| `ArrayLinear` |  | All | Copies spaced along a direction |
| `ArrayPolar` |  | All | Copies rotated around a centre |
| `BooleanDifference` | Difference, BD, Subtract | Model | Cut solids away from others |
| `BooleanIntersection` | Intersection, BI | Model | Keep only the shared volume of two solids |
| `BooleanUnion` | Union, BU | Model | Join solids into one |
| `BoundingBox` | BBox | All | Size of the box around objects |
| `Box` | B | Model | Box from two opposite corners, or corner plus height |
| `Cap` |  | Model | Fill flat openings to make a closed solid |
| `ChamferEdge` | Chamfer | Model | Bevel every edge of solids |
| `ChangeLayer` |  | All | Move objects to a layer |
| `Circle` | C | All | Circle by centre and radius on the construction plane |
| `Cone` |  | Model | Cone or truncated cone |
| `Copy` | Co, CP | All | Copy objects from one point to another |
| `Curve` | Crv | All | Control-point NURBS curve |
| `Cylinder` | Cyl | Model | Cylinder standing on the construction plane |
| `Delete` | Del, Erase | All | Delete objects |
| `Distance` | Dist | All | Distance between two points |
| `Ellipse` | El | All | Ellipse by centre and two radii |
| `Explode` | X | All | Break polysurfaces into faces and polycurves into segments |
| `ExtrudeAlong` |  | Model | Extrude objects along a direction given by two points |
| `ExtrudeCrv` | Extrude, Ext | Model | Extrude curves straight along the construction plane normal |
| `FaceNames` |  | All | List the persistent face names of an object |
| `FilletCrv` | FilletCurve | All | Round every corner of a closed flat curve |
| `FilletEdge` | Fillet, FE | Model | Round edges of solids (all edges, or named edges) |
| `FlatProfile` | Flatten, LayFlat | Draft | Copy the largest flat face of each object onto the world XY plane |
| `IfcClass` | BimType | BIM | Give objects an IFC building element class |
| `InterpCrv` | Interp | All | Smooth curve through points |
| `Join` | J | All | Join curves or surfaces that touch |
| `Layer` | La | All | Make a layer current, creating it if needed |
| `Length` | Len | All | Length of curves or edges |
| `Level` | Storey | BIM | Put objects on a building level |
| `Line` | L | All | Straight line between two points |
| `Loft` |  | Model | Surface through curves in the order picked |
| `Make2D` | M2D | Draft | Hidden-line 2D drawing of objects, laid on the construction plane |
| `Material` |  | All | Set the material of objects |
| `Mirror` | Mi | All | Mirror objects across a line on the construction plane |
| `Move` | M | All | Move objects from one point to another |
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
| `Revolve` | Rev | Model | Revolve curves around an axis |
| `Rotate` | Ro | All | Rotate objects about a centre on the construction plane |
| `Scale` | Sc | All | Scale objects equally in all directions |
| `Scale1D` |  | All | Scale objects in one direction |
| `Schedule` | BOQ | All | Quantity schedule by class, level and material |
| `Section` | Contour1 | All | Section curves where a vertical plane through a line cuts objects |
| `SectionZ` | Level cut | All | Plan cut: section curves at a height above the construction plane |
| `SelAll` |  | All | Select every visible object |
| `SelNone` |  | All | Clear the selection |
| `SetName` | Name | All | Name an object |
| `SetUserText` | UserText | All | Attach a key and value to objects (for schedules and product links) |
| `Shell` |  | Model | Hollow a solid with the given wall thickness; name faces to leave open |
| `Sphere` | Sph | Model | Sphere by centre and radius |
| `SplitByPlane` |  | Model | Cut objects into pieces with a vertical plane through a line |
| `Sweep1` |  | Model | Sweep a profile along one rail |
| `Torus` |  | Model | Ring torus |
| `Undo` | U | All | Undo the last change |
| `Volume` | Vol | All | Volume of closed solids |
| `What` | Info | All | Describe objects |
