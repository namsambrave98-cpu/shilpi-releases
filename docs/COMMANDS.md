# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
| `AnnotationOverride` | DimOverride | All | Change one setting of chosen text and dimensions, over their style |
| `ApplyBoxMapping` |  | All | Lay a texture on objects from the six sides of a box |
| `ApplyCustomMapping` |  | All | Lay a texture by the U and V of another surface held close |
| `ApplyCylindricalMapping` |  | All | Wrap a texture round objects like a label round a tin |
| `ApplyOcsMapping` |  | All | Set the axes real-size textures follow on a part: X is the grain |
| `ApplyPlanarMapping` |  | All | Lay a texture on objects from one side, like a slide on a wall |
| `ApplySphericalMapping` |  | All | Wrap a texture round objects like a map round a globe |
| `ApplySurfaceMapping` |  | All | Lay a texture along each surface's own U and V |
| `Arc` | A | All | Arc through three points |
| `Area` |  | All | Surface area |
| `Array` |  | All | Copies in rows, columns and levels |
| `ArrayLinear` |  | All | Copies spaced along a direction |
| `ArrayPolar` |  | All | Copies rotated around a centre |
| `Arrowhead` | Arrowheads | All | Arrowheads at the ends of curves |
| `AssignMaterialToFaces` |  | All | Give single faces of a part their own material |
| `AssignTexture` |  | All | Lay a picture (PNG or JPG) on objects at real size, on every side |
| `BlendSrf` |  | All | Smooth surface joining two surface edges, with handles for its shape |
| `BooleanDifference` | Difference, BD, Subtract | Model | Cut solids away from others |
| `BooleanIntersection` | Intersection, BI | Model | Keep only the shared volume of two solids |
| `BooleanUnion` | Union, BU | Model | Join solids into one |
| `BoundingBox` | BBox | All | Size of the box around objects |
| `Box` | B | Model | Box from two opposite corners, or corner plus height |
| `Cap` |  | Model | Fill flat openings to make a closed solid |
| `Centermark` | CentreMark | All | Mark the centre of circles and arcs |
| `ChamferEdge` | Chamfer | Model | Bevel every edge of solids |
| `ChangeDegree` |  | All | Change the degree of curves or surfaces |
| `ChangeLayer` |  | All | Move objects to a layer |
| `Circle` | C | All | Circle by centre and radius on the construction plane |
| `Cone` |  | Model | Cone or truncated cone |
| `ConvertDots` |  | All | Turn dots into text or points |
| `Copy` | Co, CP | All | Copy objects from one point to another |
| `CrvSeam` |  | All | Move the start of a closed curve (the shape stays) |
| `Curve` | Crv | All | Control-point NURBS curve |
| `Cylinder` | Cyl | Model | Cylinder standing on the construction plane |
| `Delete` | Del, Erase | All | Delete objects |
| `DeleteAnnotationStyle` |  | All | Delete an annotation style; what used it gets the Default style |
| `DeleteMaterial` |  | All | Delete a render material; what used it goes by layer |
| `DeleteSheet` |  | All | Remove a drawing sheet by its number |
| `Dim` |  | All | Horizontal or vertical dimension; Continue and Baseline make a chain |
| `DimAligned` |  | All | Dimension along the line between two points |
| `DimAngle` | DimAngular | All | Angle of an arc, between two lines, or from three points |
| `DimArea` |  | All | Area of closed curves, surfaces, solids or hatches; follows them |
| `DimCreaseAngle` |  | All | Angle between two flat faces |
| `DimCurveLength` |  | All | Length of curves, written on a leader or as text; follows the curves |
| `DimDiameter` |  | All | Diameter of a circle, an arc or a bend in a curve |
| `DimMoveText` |  | All | Move the text of a dimension or leader |
| `DimOrdinate` | DimOrd | All | Distance from a base point along x or y, at the end of a leader |
| `DimRadius` |  | All | Radius of a circle, an arc or a bend in a curve |
| `DimRecenterText` | DimRecentreText | All | Put dimension text back in its usual place |
| `DimRemoveOverrides` | RemoveAnnotationOverrides | All | Take text and dimensions back to their style |
| `DimRotated` |  | All | Dimension measured in a direction you give |
| `DimVolume` |  | All | Volume of solids, written on a leader or as text; follows them |
| `Distance` | Dist | All | Distance between two points |
| `Dot` | TextDot | All | A small label that always faces you and keeps its size on screen |
| `DupAnnotationStyle` | DupDimStyle | All | Copy an annotation style under a new name |
| `EdgeContinuity` |  | All | Report gap, tangency and curvature along joined edges, or between two picked edges |
| `EditMapping` |  | All | Change a mapping channel by typing numbers |
| `Ellipse` | El | All | Ellipse by centre and two radii |
| `EndBulge` |  | All | Make a curve leave its end faster or slower, keeping its direction and curvature there |
| `Explode` | X | All | Break polysurfaces into faces and polycurves into segments |
| `ExportMaterial` |  | All | Save a material with its pictures as a file (.akm) |
| `ExportPDF` | PDF | All | Write every drawing sheet to a PDF file |
| `Extend` | Ex | All | Lengthen a curve's end in a straight line |
| `ExtractCustomMappingObject` |  | All | Get back the surface kept in a custom mapping |
| `ExtrudeAlong` |  | Model | Extrude objects along a direction given by two points |
| `ExtrudeCrv` | Extrude, Ext | Model | Extrude curves straight along the construction plane normal |
| `FaceNames` |  | All | List the persistent face names of an object |
| `FilletCrv` | FilletCurve | All | Round every corner of a closed flat curve |
| `FilletEdge` | Fillet, FE | Model | Round edges of solids (all edges, or named edges) |
| `FindText` |  | All | Select text, dimensions, leaders and dots with given words, and replace the words if you like |
| `FlatProfile` | Flatten, LayFlat | Draft | Copy the largest flat face of each object onto the world XY plane |
| `GCon` |  | All | Report how two curves meet at their nearest ends: position, tangency, curvature |
| `GrainDirection` |  | All | Turn the grain of wood and brushed metal on parts |
| `Hatch` | H | All | Fill closed curves, flat surfaces, or areas you click in, with a pattern |
| `HatchBase` |  | All | Move the point hatch patterns start from |
| `HatchBoundary` | DupHatchBoundary | All | Curves round hatches |
| `HatchEdit` | EditHatch | All | Change the pattern, scale, rotation or background of hatches |
| `HatchRotation` |  | All | Set the rotation of hatches |
| `HatchScale` |  | All | Set the scale of hatches |
| `IfcClass` | BimType | BIM | Give objects an IFC building element class |
| `ImportHatchPatterns` | HatchImport | All | Add hatch patterns from a pattern file (.pat) |
| `ImportMaterial` |  | All | Bring in a material file (.akm) |
| `InsertControlPoint` |  | All | Add a control point to a curve, or a row of them to a surface, where you pick |
| `InsertEditPoint` |  | All | Add an edit point to a curve or surface where you pick (the shape stays) |
| `InsertKink` |  | All | Put a kink-ready point in a curve: a full knot where you pick (the shape stays) |
| `InsertKnot` |  | All | Add a knot to a curve or surface where you pick (the shape stays) |
| `InterpCrv` | Interp | All | Smooth curve through points |
| `Join` | J | All | Join curves or surfaces that touch |
| `JoinEdge` |  | All | Join surfaces whose edges are further apart than the usual tolerance |
| `Layer` | La | All | Make a layer current, creating it if needed |
| `Leader` | Ld | All | Arrow with a note |
| `Length` | Len | All | Length of curves or edges |
| `Level` | Storey | BIM | Put objects on a building level |
| `Line` | L | All | Straight line between two points |
| `Linetype` |  | All | Make or change a linetype: dash, gap, dash, gap ... in mm (0 is a dot) |
| `Loft` |  | Model | Surface through curves in the order picked |
| `Make2D` | M2D | Draft | Flat line drawing of objects as seen in a view, with hidden lines, on its own layers |
| `MakeNonPeriodic` |  | All | Give closed smooth curves and surfaces a fixed start that can be kinked (the shape stays) |
| `MakePeriodic` |  | All | Make closed curves and surfaces smooth all the way round |
| `MakeUniform` |  | All | Give curves and surfaces evenly spaced knots, keeping their control points |
| `MappingWidget` |  | All | Show the handles of the selected objects' texture mapping |
| `MappingWidgetOff` |  | All | Hide the texture mapping handles |
| `Match` |  | All | Change the end of a curve so it carries on from another curve or edge |
| `MatchAnnotation` |  | All | Give text and dimensions the style and settings of another |
| `MatchMapping` |  | All | Give objects the texture mapping of another object |
| `MatchSrf` |  | All | Change a surface near an untrimmed edge so it meets another surface's edge, or a chain of edges |
| `Material` |  | All | Set the material of objects |
| `MaterialByLayer` |  | All | Objects take the material of their layer |
| `Materials` |  | All | The document's materials and the built-in ones (opens the panel in the app) |
| `MergeSrf` |  | All | Make two untrimmed surfaces that share an edge into one surface |
| `Mirror` | Mi | All | Mirror objects across a line on the construction plane |
| `Move` | M | All | Move objects from one point to another |
| `MoveUVN` |  | All | Move a surface's control point along the surface's own directions |
| `NetworkSrf` |  | All | Surface through a network of curves in two directions |
| `NewAnnotationStyle` |  | All | Add a ready-made style: millimetres, metres or feet and inches at a drawing scale |
| `NewMaterial` |  | All | Make a new render material |
| `NonmanifoldMerge` |  | All | Join surfaces so that more than two may share an edge |
| `Offset` | O | All | Offset a flat curve; a negative distance goes the other way |
| `OffsetSrf` |  | Model | Offset surfaces or solids by a distance |
| `PackTextures` |  | All | Give every face its own part of the picture |
| `Pipe` |  | Model | Round solid pipe along a curve |
| `PlanarSrf` | PSrf | Model | Flat surface from closed flat curves; inner curves become holes |
| `Plane` |  | Model | Rectangular flat surface |
| `Point` | Pt | All | Place a point object |
| `Polygon` | Pol | All | Regular polygon |
| `Polyline` | PL, Pline | All | Connected straight segments |
| `ProjectToCPlane` | Project | Draft | Flatten copies of curves onto the construction plane |
| `Rectangle` | Rec, Rect | All | Rectangle by two corners on the construction plane |
| `Redo` |  | All | Redo the last undone change |
| `RefreshAllTextures` |  | All | Read the pictures from their files again |
| `RemoveControlPoint` |  | All | Take out the control point (on a surface the row) nearest a point; the shape changes a little |
| `RemoveFaceMaterials` |  | All | Take away the materials given to single faces |
| `RemoveKnot` |  | All | Remove the knot of a curve or surface nearest a point |
| `RemoveMappingChannel` |  | All | Take a mapping channel off objects (0 = all of them) |
| `RemoveMicroEdges` |  | All | Take edges and slivers of faces out that are too small to matter, and close up behind them |
| `RemoveMultiKnot` |  | All | Bring repeated knots down to one; where they are not a kink the shape stays |
| `RenderAssignMaterialToLayer` | AssignMaterialToLayer | All | Give a layer a render material: objects by layer show it |
| `RenderAssignMaterialToLayersOfObjects` |  | All | Give the layers of the picked objects a render material |
| `RenderAssignMaterialToObjects` | AssignMaterial, RenderMaterial | All | Give objects a render material (see Materials for the list) |
| `RenderMergeIdenticalMaterials` |  | All | Merge materials that look exactly alike |
| `RenderReportImageFiles` |  | All | List the pictures the materials use |
| `RenderReportMissingImageFiles` |  | All | List pictures that can't be found |
| `RevCloud` | RevisionCloud | All | A cloud of arcs round a change, along points you click or a curve |
| `Revolve` | Rev | Model | Revolve curves around an axis |
| `Rotate` | Ro | All | Rotate objects about a centre on the construction plane |
| `Scale` | Sc | All | Scale objects equally in all directions |
| `Scale1D` |  | All | Scale objects in one direction |
| `ScaleTextHeight` |  | All | Make text larger or smaller by a factor, where it stands |
| `Schedule` | BOQ | All | Quantity schedule by class, level and material |
| `Section` | Contour1 | All | Section curves where a vertical plane through a line cuts objects |
| `SectionStyleSource` |  | Model | Take objects' section style from their layer or from the clipping plane |
| `SectionZ` |  | All | Plan cut: section curves at a height above the construction plane |
| `SelAll` |  | All | Select every visible object |
| `SelAnnotation` |  | All | Select all text, dimensions, leaders and hatches |
| `SelAnnotationStyle` | SelDimStyle | All | Select everything drawn with an annotation style |
| `SelDim` |  | All | Select all dimensions |
| `SelDimAngular` |  | All | Select all angle dimensions |
| `SelDimCentermark` |  | All | Select all centre marks |
| `SelDimLinear` |  | All | Select all linear and aligned dimensions |
| `SelDimOrdinate` |  | All | Select all ordinate dimensions |
| `SelDimOverride` |  | All | Select text and dimensions with settings of their own |
| `SelDimRadial` |  | All | Select all radius and diameter dimensions |
| `SelDimTextOverride` |  | All | Select dimensions whose figure was replaced by words |
| `SelDot` |  | All | Select all dots |
| `SelMaterialName` |  | All | Select objects by the name of their render material |
| `SelNone` |  | All | Clear the selection |
| `SelNonManifold` |  | All | Select objects with an edge shared by more than two surfaces |
| `SelRenderColor` |  | All | Select objects whose material has a colour (#rrggbb or r,g,b) |
| `SetAnnotationStyle` |  | All | Change one setting of an annotation style; everything drawn with it follows |
| `SetCurrentAnnotationStyle` | SetCurrentDimStyle | All | Choose the style new text and dimensions get |
| `SetDimensionLayer` |  | All | Put new dimensions on one layer, whichever is current |
| `SetLayerSectionStyle` |  | Model | How the objects of a layer look where a clipping plane cuts them |
| `SetLinetype` |  | All | Give objects a linetype of their own (ByLayer takes it off) |
| `SetLinetypeScale` |  | All | Scale of every linetype pattern in the model views |
| `SetMaterial` |  | All | Change one setting of a material by typing it |
| `SetMaterialTexture` |  | All | Put a picture or a pattern in one of a material's texture slots |
| `SetName` | Name | All | Name an object |
| `SetObjectLinetypeScale` |  | All | Make the dashes of some objects longer or shorter |
| `SetPrintColor` |  | All | Give objects a print colour of their own (ByLayer takes it off) |
| `SetPrintWidth` |  | All | Give objects a print width of their own (ByLayer takes it off) |
| `SetSectionStyle` |  | Model | How objects look where a clipping plane cuts them |
| `SetText` | EditText, TextEdit | All | Change the words of text, a dimension or a leader (<> is the measurement) |
| `SetUserText` | UserText | All | Attach a key and value to objects (for schedules and product links) |
| `Sheet` | NewSheet | All | New drawing sheet with views of the selection (or everything) and a title block |
| `Shell` |  | Model | Hollow a solid with the given wall thickness; name faces to leave open |
| `Sphere` | Sph | Model | Sphere by centre and radius |
| `Split` |  | All | Cut curves, surfaces or solids into pieces where cutting objects cross them |
| `SplitByPlane` |  | Model | Cut objects into pieces with a vertical plane through a line |
| `SrfSeam` |  | All | Move the seam of a closed surface (the shape stays) |
| `Sweep1` |  | Model | Sweep a profile along one rail |
| `SynchronizeRenderColors` |  | All | Give objects a plain material of the colour they are drawn in |
| `Table` |  | All | A table of words and figures; the first row is its heading |
| `Text` | T | All | Place text on the construction plane |
| `TextObject` |  | All | Letters as curves, surfaces or solids |
| `TitleBlock` | Title | All | Fill in a title block field for every sheet |
| `Torus` |  | Model | Ring torus |
| `Trim` | Tr | All | Cut curves or surfaces at cutting objects and remove the picked parts |
| `Undo` | U | All | Undo the last change |
| `UnjoinEdge` |  | All | Let the surfaces on both sides of joined edges go |
| `UnpackTextures` |  | All | Every face shows the whole picture again |
| `Unwrap` |  | All | Cut parts along seams and lay their faces flat for a texture |
| `UVEditor` |  | All | Open the editor for unwrapped textures |
| `Volume` | Vol | All | Volume of closed solids |
| `Weight` |  | All | Set the weight of control points: more than 1 pulls the shape closer |
| `What` | Info | All | Describe objects |
