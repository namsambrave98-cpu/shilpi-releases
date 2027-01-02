# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command. Commands about the screen itself (views, panels, windows) are in the user guide.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
| `-Layer` | LayerSet | All | Make and change layers by typing: what to do, the layer, then the new value |
| `-Layout` |  | All | A new page to print on, with details already placed |
| `-LayoutProperties` |  | All | Change a page's size |
| `-Print` |  | All | Print layouts at their true size to a PDF, or to SVG, PNG or JPG files |
| `-PrintView` |  | All | Print a model view to a PDF, SVG, PNG or JPG file: everything in it, on one sheet at a scale |
| `-SheetTemplate` |  | All | A new page with a border and title block from a template |
| `3DFace` |  | All | One mesh face by three or four corners; Chain=Yes goes on face after face |
| `4View` |  | All | Four views: Top, Front, Right and Perspective |
| `AddGuide` |  | All | Endless guide lines that the cursor snaps to |
| `AddLevel` | NewLevel | All | Add or move a building level (storey) at an elevation |
| `AddMissingBlockAttributeKeys` |  | All | Give every use of a block the attributes that its texts ask for and it doesn't have yet |
| `AddNgonsToMesh` |  | All | Show flat groups of mesh faces as one face each |
| `AddObjectsToBlock` |  | All | Move objects into a block; every use of it gets them |
| `AddTitleBlock` |  | All | A border and a title block on a layout, filled in from the layout's text, the file and the page |
| `AddToGroup` |  | All | Add objects to the group of another object, or to the group of a Name |
| `Align` |  | All | Line objects up by their edges or centres, or onto a curve, a line or a plane |
| `AlignProfiles` |  | Model | Move and stretch a curve so that it is as long as another one in a direction |
| `AlignVertices` |  | Model | Bring mesh vertices that nearly meet to one place, within one mesh or between several |
| `Angle` |  | All | Measure the angle between two lines given by points, or two straight curves or edges (TwoObjects=Yes) |
| `AnnotationOverride` | DimOverride | All | Change one setting of chosen text and dimensions, over their style |
| `ApplyBoxMapping` |  | All | Lay a texture on objects from the six sides of a box |
| `ApplyCrv` | ApplyCurves | All | Wrap curves drawn on the XY plane onto a surface, reading x and y as its (u, v) |
| `ApplyCustomMapping` |  | All | Lay a texture by the U and V of another surface held close |
| `ApplyCylindricalMapping` |  | All | Wrap a texture round objects like a label round a tin |
| `ApplyDecal` | Decal | All | Stick a picture on objects, on top of their material: a label, a sign, a logo |
| `ApplyMesh` |  | All | Lay a mesh's faces out on a surface, following its texture coordinates |
| `ApplyMeshUVN` |  | All | Lay meshes and points over a surface: their width and depth go along it, their height stands on it |
| `ApplyOcsMapping` |  | All | Set the axes real-size textures follow on a part: X is the grain |
| `ApplyPlanarMapping` |  | All | Lay a texture on objects from one side, like a slide on a wall |
| `ApplySphericalMapping` |  | All | Wrap a texture round objects like a map round a globe |
| `ApplySurfaceMapping` |  | All | Lay a texture along each surface's own U and V |
| `Arc` | A | All | Arc by centre, start and end or angle (Midpoint, Length); StartPoint (start, end, point on arc); ThroughPoint (start, point on arc, end); Direction (start, direction at the start, end) |
| `ArcBlend` |  | All | Two arcs that join two curves at the ends you click, tangent to both; Ratio shares the length, Join=Yes makes one curve |
| `Area` |  | All | Area of surfaces, solids and closed flat curves |
| `AreaCentroid` |  | All | Mark the area centroid of surfaces or closed flat curves with a point |
| `AreaMoments` |  | All | Report area, centroid, moments of inertia and radii of gyration |
| `Array` | ArrayRect | All | Copies in rows, columns and levels along the construction plane's axes |
| `ArrayCrv` |  | All | Copies spaced along a curve, turning with it |
| `ArrayCrvOnSrf` |  | All | Copies along a curve on a surface, standing on the surface's normal |
| `ArrayHole` |  | Model | Copy a hole in rows and columns (Angle turns them, GridAngle slants them) |
| `ArrayHolePolar` |  | Model | Copy a hole round a centre point |
| `ArrayLinear` |  | All | Copies spaced along a line |
| `ArrayPolar` | PolarArray | All | Copies turned around a centre or an axis |
| `ArraySrf` |  | All | Copies of objects in rows and columns over a surface or one face of a solid, following its normal |
| `Arrowhead` | Arrowheads | All | Arrowheads at the ends of curves |
| `AssignBlankTexture` |  | All | Give objects a new empty picture as texture, to paint on in another program |
| `AssignMaterialToFaces` |  | All | Give single faces of a part their own material |
| `AssignTexture` |  | All | Lay a picture (PNG or JPG) on objects at real size, on every side |
| `Audit` |  | All | Check every object of the document |
| `Audit3dmFile` |  | All | Check a file without opening it in place of this one |
| `AutomaticSubDFromMesh` | AutoSubDFromMesh | Model | A smooth SubD of few faces over a mesh |
| `AutoSurface` | MeshToSurfaces | Model | Turn an organic mesh (sculpture, scan) into a smooth polysurface within a tolerance, ready for STEP. Dense scans get one smooth net over everything; Method=Old wraps them the former way |
| `Bake` |  | All | Turn the colour patterns of objects into pictures, for programs that only know pictures |
| `BakeMapping` |  | All | Turn a texture mapping into coordinates of the object's own, as it lies now; the UV editor can then change them |
| `Bend` |  | All | Bend objects along a spine, by an angle or to where the end of the spine should point; Symmetric=Yes bends both ways from the start of the spine |
| `Bevel` |  | Model | Cut edges off by a strip of faces |
| `BlendCrv` | Blend | All | Curve that joins two curves smoothly, at the ends you click; SecondEnd sets the other end's continuity, Join=Yes makes one curve |
| `BlendEdge` |  | Model | Round edges with a curvature-continuous blend (smoother than FilletEdge) |
| `BlendMaterials` |  | All | Make a material that mixes two others, evenly or by a picture or pattern |
| `BlendSrf` |  | All | Smooth surface joining two surface edges, with handles for its shape |
| `Block` | B, BlockDefinition | All | Make a block from objects: kept once, used in many places |
| `BlockBasePoint` |  | All | Set a block's base point where you click on one of its uses; every use stays where it is |
| `BlockEdit` | EditBlock, Refedit | All | Edit a block in place; every use of it follows |
| `BlockEditEnd` | Refclose | All | Finish editing a block in place |
| `BlockResetScale` | ResetBlock | All | Give blocks back the size they were made with |
| `Boolean2Objects` |  | Model | Boolean of two objects, choosing which result to keep |
| `BooleanDifference` | Difference, BD, Subtract | Model | Cut solids away from others (DeleteInput=No keeps the originals) |
| `BooleanIntersection` | Intersection, BI | Model | Keep only what the first set of solids shares with the second |
| `BooleanSplit` |  | Model | Split solids into the parts inside and outside other objects |
| `BooleanUnion` | Union, BU | Model | Join solids into one (DeleteInput=No keeps the originals) |
| `Boss` |  | Model | Extrude flat closed curves into a solid and join them to it |
| `Bounce` |  | Model | Path of a ray that bounces off surfaces |
| `BoundingBox` | BBox | All | Make the box around objects and give its size (CoordinateSystem=CPlane; Cumulative=No makes one for each) |
| `Box` | B | Model | Box: two corners of its base and a height (Enter: as the width), or 3Point, Diagonal, Center, Vertical, EdgeMidpoint or Cube |
| `BoxEdit` |  | All | Set the size, scale, position and rotation of objects by numbers |
| `Bridge` |  | Model | Join two sets of faces, or two openings, by a tunnel |
| `BringForward` |  | All | Draw flat objects one step further to the front |
| `BringToFront` |  | All | Draw flat objects over all others |
| `Cage` |  | Model | Box of points to bend other objects with (CageEdit ties them to it) |
| `CageEdit` |  | Model | Bend objects smoothly by moving the points of a cage, a curve or a surface |
| `Calc` |  | All | A calculator: 2*(3+4)^2, sqrt(2), sin(30); ans is the last answer |
| `CalcRPN` |  | All | A calculator that takes numbers first and signs after: 3 4 + 2 * |
| `Cap` |  | Model | Fill flat openings to make a closed solid |
| `Catenary` |  | All | Hanging chain between two points, by how far it sags, its Length, or a point it goes ThroughPoint |
| `Centermark` | CentreMark | All | Mark the centre of circles and arcs |
| `Chamfer` |  | All | Bevel the corner between two curves |
| `ChamferEdge` |  | Model | Bevel edges of solids: the ones you pick, or all of them |
| `ChamferSrf` |  | All | Bevel between two crossing surfaces, trimming them back; SecondDistance gives the second surface its own |
| `ChangeDegree` |  | All | Change the degree of curves or surfaces |
| `ChangeLayer` |  | All | Move objects to a layer, named or that of another object (FromObject) |
| `ChangeNumber` |  | Structural | Give a part's mark (and its equals) another number. Assembly=Yes for the assembly mark |
| `ChangeSpace` |  | All | Move objects from the model to the page through the active detail, or the other way |
| `ChangeToCurrentLayer` |  | All | Move objects to the current layer |
| `Check` |  | All | Check objects for bad geometry: validity, tolerance and open edges |
| `Circle` | C | All | Circle by centre and radius (Diameter, Circumference, Area, Orientation), by 2Point, 3Point, Vertical, AroundCurve, FitPoints or Tangent (to two curves and a radius, or to three) |
| `Clash` |  | Model | Find objects of two sets that touch, overlap or come too near |
| `ClearAllObjectDisplayModes` |  | All | Show every object as the view does |
| `ClearClippingSections` |  | Model | Stop clipping planes cutting the view being worked in, or every view |
| `ClearDrawOrder` |  | All | Draw objects in their ordinary order again |
| `ClearNumbers` |  | Structural | Take all marks off and forget the numbers used |
| `ClearUndo` |  | All | Forget the steps Undo could take back, to free memory |
| `ClippingDrawings` |  | All | Drawings of what clipping planes cut, laid flat; UpdateClippingDrawings draws them again |
| `ClippingPlane` |  | Model | A clipping plane: everything on one side of it is hidden in the views it cuts |
| `ClippingPlaneLayers` |  | Model | Choose the layers a clipping plane cuts, or leaves alone |
| `ClippingPlaneObjects` | SelectiveClipping | Model | Choose the objects a clipping plane cuts, or leaves alone |
| `ClippingPlaneProperties` |  | Model | Change clipping planes from the command line: depth, what they cut, label, side; Enter says how they are |
| `ClippingSections` |  | Model | Section curves where the clipping planes that are on cut the objects |
| `CloseCrv` |  | All | Close open curves with a straight segment, or by moving the end to the start |
| `ClosestPt` |  | All | Mark the point on objects nearest to a picked point |
| `CollapseMeshEdge` |  | All | Shrink picked mesh edges to a point |
| `CollapseMeshFace` |  | All | Shrink picked mesh faces to a point |
| `CollapseMeshFacesByArea` |  | All | Shrink mesh faces with an area in a range to nothing |
| `CollapseMeshFacesByAspectRatio` |  | All | Shrink mesh faces that are long and thin to nothing |
| `CollapseMeshFacesByEdgeLength` |  | All | Shrink mesh faces with an edge length in a range to nothing |
| `CollapseMeshVertex` |  | All | Take a mesh vertex out by moving it onto a neighbour |
| `Column` |  | All | Rectangular column centred on a point, from the current level up |
| `CommandHelp` |  | All | Explain a command: CommandHelp <name> |
| `CommandHistory` |  | All | List the recent commands |
| `CommandList` |  | All | Count the commands by group |
| `Commands` |  | All | Count the commands by group |
| `ComputeVertexColors` |  | All | Colour a mesh's vertices from its object's colour or a slope |
| `Cone` |  | Model | Cone with a point on a round base (2Point, 3Point, Diameter); Solid, Direction (to a point) |
| `Conic` |  | All | Conic by start, end, apex (where the end tangents meet) and a point it passes through or rho (0.5: a parabola); Apex gives start, apex, end |
| `Connect` |  | All | Bring two curves to the point where they meet |
| `ConnectSrf` |  | All | Extend or trim two surfaces so they meet |
| `ConstructGrids` |  | Model | Lay a grid on every patch of a network, to check before surfacing; tangled cells show red |
| `ConstructPatches` |  | Model | Lay a network of four-sided patches over a mesh, to check or edit before surfacing |
| `ContinueCurve` |  | All | Go on drawing a curve with more control points |
| `ContinueInterpCrv` |  | All | Go on drawing a curve through more points |
| `Contour` |  | All | Section curves through objects at even spacing (curves give points); Range=Yes stops at the two points given |
| `Convert` | ConvertCurves | All | Turn curves into lines, or into arcs and lines (MaxLength: no new piece longer than that) |
| `ConvertDots` |  | All | Turn dots into text or points |
| `ConvertExtrusion` |  | All | Turn extrusions into polysurfaces |
| `ConvertTextToBlockAttribute` |  | All | Turn a text into one that each use of a block fills in for itself, like the number on a door |
| `ConvertToBeziers` |  | All | Split curves into their single-span Bezier pieces, joined |
| `ConvertToSingleSpans` |  | Model | Split surfaces at their knots into pieces of one span each |
| `Copy` | Co, CP | All | Copy objects from one point to others |
| `CopyCPlaneToAll` |  | All | Use the active view's construction plane in every view |
| `CopyHole` |  | Model | Copy a hole to other places |
| `CopyLayout` |  | All | A copy of a page with everything on it |
| `CopyLinkedBlockDefinition` |  | All | Make a block of the document's own from one linked to a file |
| `CopyToLayer` |  | All | Copy objects onto another layer, named (made if needed) or that of another object (FromObject) |
| `CPlane` | CP0 | All | Set the active view's construction plane: an origin, an object, a surface, a curve, three points, the view and more |
| `CPlane3Pt` | CP3 | All | Construction plane through an origin, an x-axis point and a y-direction point |
| `CPlaneElevation` | CPE | All | Raise or lower the construction plane along its normal |
| `CPlaneObject` | CPObj | All | Construction plane on a flat curve, face or surface |
| `CPlaneOrigin` | CPO | All | Move the construction plane's origin |
| `Crease` |  | Model | Make edges of a SubD or a mesh sharp |
| `CreaseSplitting` |  | All | Split surfaces where they fold as soon as they are made, or not |
| `CreateRegions` |  | All | Closed outlines of every area that curves enclose |
| `CreateSolid` |  | Model | Make closed solids from surfaces that meet or cross and enclose a space |
| `CreateUniqueBlock` |  | All | Give a use of a block a definition of its own |
| `CreateUVCrv` |  | All | Lay a surface's trim curves flat on the XY plane in its (u, v) space |
| `Crv2View` | CurveFrom2Views | Model | The curve in space that looks like two flat curves from their own sides |
| `CrvDeviation` |  | All | Report how far apart two curves are: largest and smallest gaps |
| `CrvEnd` |  | All | Points where curves end |
| `CrvSeam` |  | All | Move the start of closed curves (the shapes stay); Flip turns them the other way |
| `CrvStart` |  | All | Points where curves start |
| `CSec` |  | Model | Cross-section curves through profile curves, where a line cuts across them (Several: line after line) |
| `CullDegenerateMeshFaces` |  | All | Remove mesh faces without an area |
| `CurrentLevel` | SetLevel | All | Choose the level new walls, slabs and columns go on |
| `Curvature` |  | All | Report the curvature of a curve or surface at a point; MarkCurvature=Yes draws the circle of a curve's bend |
| `CurvatureAnalysis` |  | All | Colour surfaces by curvature (give the radius to show red) |
| `CurvatureAnalysisOff` |  | All | Turn curvature colours off |
| `CurvatureGraph` |  | All | Curvature comb on the selected curves |
| `CurvatureGraphOff` |  | All | Hide curvature combs |
| `Curve` | Crv | All | Control-point NURBS curve: Degree, AutoClose, PersistentClose, Close, Sharp, Undo |
| `CurveBoolean` |  | All | Click the areas between crossing flat curves and their outlines are drawn; the curves stay unless DeleteInput says otherwise |
| `CurveThroughPolyline` |  | All | Smooth curve through the corners of polylines; CurveType=ControlPoint takes them as control points (Degree) |
| `CurveThroughPt` |  | All | Smooth curve through point objects, in the order picked; CurveType=ControlPoint takes them as control points (Degree) |
| `CurveThroughSrfControlPt` |  | All | Interpolated curve through one row of a surface's control points |
| `CutPlane` |  | Model | Flat surfaces through objects along a line, to cut with; 3Point for a tilted one, Level for one along the construction plane |
| `CutVolume` |  | Model | The volume a closed solid shares with a box |
| `Cylinder` | Cyl | Model | Cylinder on a round base (2Point, 3Point, Diameter); BothSides, Solid, Direction (to a point) |
| `DecimationMaster` | Decimate | All | Fewer triangles with the least change of form |
| `DeformMesh` |  | All | Smooth, polish, inflate, roughen, bend, twist, taper or stretch meshes |
| `Delete` | Del, Erase | All | Delete objects |
| `DeleteAnnotationStyle` |  | All | Delete an annotation style; what used it gets the Default style |
| `DeleteBlock` |  | All | Delete a block and every use of it |
| `DeleteFaces` |  | Model | Take faces out of SubD objects and meshes |
| `DeleteHatchPattern` |  | All | Take a hatch pattern that nothing is drawn with out of this file |
| `DeleteLayout` |  | All | Delete a page and what is on it |
| `DeleteMaterial` |  | All | Delete a render material; what used it goes by layer |
| `DeleteMeshFaces` |  | All | Delete picked mesh faces |
| `DeleteMeshNgons` |  | All | Show the single faces of mesh ngons again |
| `DeleteSheet` |  | All | Remove a drawing sheet by its number |
| `DeleteSubCrv` |  | All | Remove the piece of a curve between two points, leaving the rest |
| `DeleteUnusedMaterials` |  | All | Delete the materials that no object, block, layer or ground uses |
| `Detail` |  | All | A window on the page that shows the model |
| `DetailDisplay` |  | All | How a detail draws the model, on screen and in print |
| `DetailDrawingScale` |  | All | Give details a scale as it is written on a drawing: 1:50, 2:1, 1/4"=1'-0" |
| `DetailLock` |  | All | Lock details, so their view and scale stay as they are |
| `DetailProjection` |  | All | The view a detail shows |
| `DetailScale` |  | All | The scale of details: a length on the page and what it is in the model |
| `DetailUnlock` |  | All | Unlock details |
| `DetectContours` |  | Model | Draw a mesh's main edges and crest lines as curves |
| `DevLoft` |  | All | A developable (unrollable) surface between two rails |
| `Diameter` |  | All | Report the diameter of a circle or arc |
| `Dim` | DimLinear, Dimension | All | Horizontal or vertical dimension; Continue and Baseline make a chain |
| `DimAligned` | DimA | All | Dimension along the line between two points |
| `DimAngle` | DimAngular | All | Angle of an arc, between two lines, or from three points |
| `DimArea` |  | All | Area of closed curves, surfaces, solids, meshes or hatches; follows them |
| `DimCreaseAngle` |  | All | Angle between two flat faces |
| `DimCurveLength` |  | All | Length of curves, written on a leader or as text; follows the curves |
| `DimDiameter` | DimD | All | Diameter of a circle, an arc or a bend in a curve |
| `DimensionsFollow` | AssociativeDimensions | All | Tie new dimensions to the corners, edges and centres they are placed on, so that they follow them |
| `DimMoveText` |  | All | Move the text of a dimension or leader |
| `DimOrdinate` | DimOrd | All | Distance from a base point along x or y, at the end of a leader |
| `DimRadius` | DimR | All | Radius of a circle, an arc or a bend in a curve |
| `DimRecenterText` | DimRecentreText | All | Put dimension text back in its usual place |
| `DimRemoveOverrides` | RemoveAnnotationOverrides | All | Take text and dimensions back to their style |
| `DimRotated` |  | All | Dimension measured in a direction you give |
| `DimVolume` |  | All | Volume of solids and closed meshes, written on a leader or as text; follows them |
| `Dir` |  | All | Show which way curves run and which way surfaces face, and flip them; ReverseU, ReverseV and SwapUV turn a surface's directions |
| `DirectionalLight` |  | Model | Light from one direction everywhere, like a second sun |
| `DisableClippingPlane` |  | Model | Stop clipping planes cutting the view being worked in, or every view (they stay in the model) |
| `DisableOsnap` |  | All | Turn object snaps on or off |
| `DisplayQuality` |  | All | How finely curved surfaces are drawn in this file: Jagged (faster), Normal, Smooth (slower) or Custom with Angle and Distance |
| `Distance` | Dist | All | Distance and angles between two points, in the file's unit or another (Units) |
| `Distribute` |  | All | Space three or more objects evenly between the outer two, or a set distance apart |
| `Divide` |  | All | Mark points that split curves into equal lengths, by number of segments or by Length: Split, MarkEnds, GroupOutput |
| `DivideAlongCreases` |  | Model | Split surfaces where they fold |
| `DivideMesh` |  | All | Every face into four, rounding the form (ZBrush Divide) |
| `Domain` |  | All | The parameter range of a curve or surface |
| `Dot` | TextDot | All | A small label that always faces you and keeps its size on screen |
| `DoubleSidedMaterial` |  | All | Make a material that shows one material on the front of faces and another on the back |
| `DraftAngleAnalysis` |  | All | Colour faces by their draft angle to the construction plane (give the angles, or Direction=X) |
| `DraftAngleAnalysisOff` |  | All | Turn draft angle colours off |
| `DraftAnglePoint` |  | All | The draft angle of a surface at a point, against the construction plane |
| `DraftCurve` | DraftAngleCurve | All | Curves where surfaces turn through a draft angle to the construction plane (0: the parting line) |
| `Drape` |  | All | Lay a surface over the objects below a rectangle, like a sheet dropped on them (SamplesV, Spacing, Objects=Selected) |
| `DrapePt` |  | Model | Points of a grid dropped onto objects |
| `DupAnnotationStyle` | DupDimStyle | All | Copy an annotation style under a new name |
| `DupBorder` |  | All | Copy the open border of surfaces and polysurfaces as curves |
| `DupEdge` |  | All | Copy edges as curves |
| `DupFaceBorder` |  | All | Copy the borders of faces as curves |
| `DupLayer` |  | All | Make a copy of a layer, with or without its objects |
| `DuplicateBlock` |  | All | Make a second block with the same contents under a new name |
| `DupMeshEdge` |  | All | Copy picked mesh edges as curves |
| `DupMeshHoleBoundary` |  | All | Copy the border of mesh holes as curves: pick an edge of each |
| `DynaMesh` |  | All | Make meshes again as even quads, joining overlapping parts into one (ZBrush DynaMesh) |
| `EarthAnchorPoint` |  | All | Where on Earth a point of the model is |
| `EdgeContinuity` |  | All | Report gap, tangency and curvature along joined edges, or between two picked edges |
| `EdgeSrf` |  | All | Surface from 2, 3 or 4 edge curves |
| `EditClippingDrawings` |  | Model | Change what clipping drawings show |
| `EditDecal` |  | All | Change a decal of objects by typing |
| `EditLightByHighlight` |  | Model | Move a light so that its highlight falls where you click, seen from this view |
| `EditMapping` |  | All | Change a mapping channel by typing numbers |
| `Ellipse` | El | All | Ellipse by centre and radii, or by Diameter, Corner or FromFoci |
| `Ellipsoid` |  | Model | Ellipsoid by centre and three radii, or by Diameter, Corner or FromFoci |
| `EMap` |  | All | Environment map analysis in shaded views |
| `EMapOff` |  | All | Turn the environment map off |
| `EnableClippingPlane` |  | Model | Let clipping planes cut the view being worked in, or every view |
| `EnablePage` | LeaveDetail | All | Go back from a detail to the page |
| `EndBulge` |  | All | Make a curve leave its end faster or slower, keeping its direction and curvature there |
| `EnterDetail` | EnableDetail | All | Work on the model inside a detail (double-clicking it does the same) |
| `Environments` |  | Model | What is round the model: a studio, a sky, a colour or a panorama picture |
| `EvaluatePt` |  | All | Report the coordinates of a point in world and construction plane terms |
| `EvaluateUVPt` |  | All | Report the (u, v) parameters of a point on a surface |
| `ExactSurface` |  | Model | Turn a mesh of a machined part into exact planes, cylinders, cones, spheres and tori |
| `Explode` | X | All | Break polysurfaces into faces and polycurves into segments |
| `ExplodeBlock` |  | All | Take blocks apart down to plain objects |
| `ExportBitmaps` |  | All | Save the pictures kept in the document as files |
| `ExportBlock` |  | All | Write what a block holds to a file of its own |
| `ExportClippingDrawings` |  | All | Export the drawings of clipping planes to a file |
| `ExportClippingSectionInfo` |  | All | Save what clipping planes cut as a table: object, layer, area and outline length |
| `ExportIFC` | IFC | All | Write the model as an IFC4 file for other BIM software |
| `ExportLayoutUserText` |  | All | Write the words of every layout to a CSV file |
| `ExportLinkedBlocks` |  | All | Save every linked block as a file in a folder |
| `ExportMaterial` |  | All | Save a material with its pictures as a file (.akm) |
| `ExportNC` | NCFiles, CreateNCFiles | Structural | Write DSTV cutting files (.nc1), one for each part mark |
| `ExportPDF` | PDF | All | Write every drawing sheet to a PDF file |
| `ExportPlateDXF` | PlateDXF | Structural | Write the outline of each plate mark as a DXF file |
| `ExportWithOrigin` |  | All | Export objects with a point of your choice as the origin |
| `Extend` | Ex, ExtendDynamic | All | Make a curve longer: by a length, to a point, or to other objects |
| `ExtendCrvOnSrf` |  | Model | Make a curve on a surface longer, to the surface's edges |
| `ExtendSrf` |  | All | Lengthen a surface past the edge nearest a point: Type=Smooth or Line; Merge=No adds the new part on its own |
| `ExtractAnalysisMesh` | CurvatureColours, CurvatureColors | All | Copy a finer mesh, as the surface analysis displays use; Colours= paints it by the surface's curvature |
| `ExtractBadSrf` |  | Model | Pull the faces that fail the check out of polysurfaces, as separate surfaces |
| `ExtractClippingSections` |  | Model | Curves and hatches where clipping planes cut objects |
| `ExtractClippingSlices` |  | Model | Surfaces where clipping planes cut solids |
| `ExtractConnectedMeshFaces` |  | All | Take out the mesh faces around a picked one, as far as the mesh bends less than an angle |
| `ExtractControlPolygon` |  | All | Polylines through the control points of curves and surfaces; the cage of a SubD |
| `ExtractCurvatureGraph` |  | All | The curvature graph of curves as lines and a curve |
| `ExtractCustomMappingObject` |  | All | Get back the surface kept in a custom mapping |
| `ExtractDuplicateMeshFaces` |  | All | Take out mesh faces that lie twice in the same place |
| `ExtractIsocurve` | Isocurve | All | Copy the U or V isocurve of a surface through a point; ExtractAll=Yes takes every knot line, Several takes more places |
| `ExtractLineTypeSegments` | ExplodeLinetype | All | Turn the dashes of curves into separate curves |
| `ExtractMeshEdges` |  | All | Copy mesh edges as curves: unwelded, open, or bent more than an angle |
| `ExtractMeshFaces` |  | All | Take picked faces out of meshes |
| `ExtractMeshFacesByArea` |  | All | Take out mesh faces with an area in a range |
| `ExtractMeshFacesByAspectRatio` |  | All | Take out mesh faces that are long and thin |
| `ExtractMeshFacesByDraftAngle` |  | All | Take out mesh faces by their slope to the construction plane |
| `ExtractMeshFacesByEdgeLength` |  | All | Take out mesh faces with an edge length in a range |
| `ExtractMeshPart` |  | All | Take out the part of a mesh around a picked face, up to its unwelded edges |
| `ExtractNonManifoldMeshEdges` |  | All | Take out the mesh faces at edges shared by more than two faces |
| `ExtractOriginalCaptives` |  | Model | Copies of bent objects as they were before a cage bent them |
| `ExtractPipedCurve` |  | Model | The centre line of pipes |
| `ExtractPt` |  | All | Place point objects at the corners (vertices) of curves, surfaces and solids |
| `ExtractRenderMesh` |  | All | Copy the mesh that shaded views show |
| `ExtractSrf` |  | All | Separate faces from a polysurface or solid |
| `ExtractSubCrv` |  | All | Copy the piece of a curve between two points, or from a point for a length, as a new curve |
| `ExtractUVMesh` |  | All | Flat mesh of the texture coordinates of objects, one unit square large or at real size |
| `ExtractWireframe` |  | Model | Curves where a wireframe view draws lines on surfaces and solids |
| `ExtrudeAlong` |  | Model | Extrude objects along a direction given by two points |
| `ExtrudeCrv` | Extrude, Ext | Model | Extrude curves straight, square to their own plane (lines and crooked curves along the construction plane normal); Solid=No leaves the ends open |
| `ExtrudeCrvAlongCrv` |  | All | Extrude curves along a path curve |
| `ExtrudeCrvTapered` |  | All | Extrude flat curves with a draft angle: closed ones narrow, open ones lean to one side |
| `ExtrudeCrvToPoint` |  | All | Extrude curves to a single point (cones and pyramids) |
| `ExtrudeMesh` |  | All | Pull picked mesh faces out, with walls along their border |
| `ExtrudeSrf` |  | All | Extrude surfaces into solids along the construction plane normal; BothSides, DeleteInput, Direction, SetBasePoint, Solid=No for the sides alone |
| `ExtrudeSrfAlongCrv` |  | All | Extrude surfaces along a path curve into solids |
| `ExtrudeSrfTapered` |  | All | Extrude flat surfaces with a draft angle |
| `ExtrudeSrfToPoint` |  | All | Extrude a surface to a point (a closed pyramid or cone) |
| `ExtrudeSubD` |  | Model | Push faces or open edges of a SubD or mesh out by a distance |
| `FaceNames` |  | All | List the persistent face names of an object |
| `Fair` |  | All | Smooth out wiggles in curves while staying within a tolerance |
| `Fill` |  | Model | Close openings of SubD objects and meshes with a face |
| `Fillet` | F | All | Round the corner between two curves |
| `FilletCorners` |  | All | Round every corner of polylines and joined curves |
| `FilletCrv` | FilletCurve | All | Round every corner of a closed flat curve |
| `FilletEdge` | FE | Model | Round edges of solids: the ones you pick, or all of them |
| `FilletSrf` |  | All | Round between two crossing surfaces, trimming them back |
| `FilletSrfCrv` |  | All | Fillet surface between a surface and a curve: tangent to the surface, through the curve |
| `FilletSrfToRail` |  | All | Fillet that leaves the first surface along a rail curve and meets the second |
| `FillMeshHole` |  | All | Close one hole of a mesh: pick an edge of its border |
| `FillMeshHoles` |  | All | Close every hole of a mesh |
| `Fin` |  | All | A strip standing out from a surface along a curve on it |
| `FindText` |  | All | Select text, dimensions, leaders and dots with given words, and replace the words if you like |
| `FitCrv` |  | All | Rebuild curves as one smooth curve of a set degree within a tolerance (AngleTolerance: keep sharp corners) |
| `FitCurveToSurface` |  | All | Fit curves onto a surface so they lie on it |
| `FitSrf` |  | All | Refit surfaces with fewer control points within a tolerance; DeleteInput=No keeps the old ones |
| `FitSurfaces` |  | Model | Fit smooth surfaces to a mesh over a patch network, within a tolerance |
| `FixedLengthCrvEdit` |  | Model | Pull a point of a curve somewhere else; its length and its ends stay |
| `FlatProfile` | Flatten, LayFlat | Draft | Copy the largest flat face of each object onto the world XY plane |
| `FlattenSrf` |  | All | Flat outline curves of a developable surface, laid at the world origin |
| `Flip` |  | All | Reverse the normal direction of surfaces (or the side a clipping plane cuts) |
| `Flow` |  | All | Carry objects from a base curve to a target curve. Pick both near the ends that belong together, or use Line to give each as two points; Stretch=No keeps true lengths, Rigid=Yes moves objects without bending them |
| `FlowAlongSrf` |  | All | Carry objects from one surface onto another, keeping their place and height on it; Plane=Yes draws a flat base by two corners |
| `FoldFace` |  | Model | Turn faces of a solid or a joined surface about an axis; the faces around follow |
| `FromDetail` | ProjectedDetail | All | A detail beside another, showing the view that belongs on that side, at the same scale and in line with it |
| `Fullscreen` |  | All | Fill the screen with the window, or restore it |
| `GCon` |  | All | Report how two curves meet at the ends you click: position, tangency, curvature |
| `GetDocumentUserText` |  | All | Say what the document keeps under a key |
| `GetUserText` |  | All | Say the user text of objects |
| `GrainDirection` |  | All | Turn the grain of wood and brushed metal on parts |
| `Grid` |  | All | Turn the active view's grid on or off |
| `GroundPlane` |  | Model | The ground under the model in Rendered views and pictures |
| `Group` |  | All | Group objects so they are picked together |
| `Gumball` |  | All | Turn the gumball on or off |
| `GumballAlignment` |  | All | Align the gumball to the construction plane or the world |
| `GumballRelocate` |  | All | Move the gumball without its objects: a new origin, then points for x and y (Enter keeps the directions) |
| `HandleCurve` |  | All | Curve drawn by points with handles, as in drawing programs (Closed joins the last point to the first) |
| `Hatch` | H | All | Fill closed curves, flat surfaces, or areas you click in, with a pattern |
| `HatchBase` |  | All | Move the point hatch patterns start from |
| `HatchBoundary` | DupHatchBoundary | All | Curves round hatches |
| `HatchEdit` | EditHatch | All | Change the pattern, scale, rotation or background of hatches |
| `HatchRotation` |  | All | Set the rotation of hatches |
| `HatchScale` |  | All | Set the scale of hatches |
| `HBar` |  | Model | Change a curve's direction at a point with a handle; the point stays |
| `Heightfield` |  | All | A surface from an image's brightness (white is high) |
| `Helix` |  | All | Helix by axis and radius (click where it starts): Vertical, AroundCurve, Diameter, Turns or Pitch, Twist |
| `Help` |  | All | Explain a command: Help <name> |
| `Hide` |  | All | Hide objects (Show brings them back; Name= keeps them as a set for ShowNamed) |
| `HideInDetail` |  | All | Hide objects in the active detail only |
| `HideInOtherDetails` |  | All | Hide objects in every other detail of the page, so that they show in the active one only |
| `HideLayersInDetail` |  | All | Turn off the layers of the picked objects in the active detail only |
| `HideSwap` |  | All | Hide what is shown and show what is hidden |
| `History` |  | All | Record history (outputs follow their inputs) and remake outputs when inputs change |
| `HistoryPurge` |  | All | Forget the history of objects: they stop following their inputs |
| `HistoryUpdate` |  | All | Remake every object that has history from its inputs now |
| `Hydrostatics` |  | Model | How a closed body floats: volume, centre and areas below a water level |
| `Hyperbola` |  | All | One branch of a hyperbola by centre, focus and end; Vertex (centre, vertex, end), FromVertex (vertex, focus, end), FromFoci (both foci, end) |
| `Hyperlink` |  | All | Tie a web address or a file to objects (empty takes it away) |
| `IfcClass` | BimType | BIM | Give objects an IFC building element class |
| `IgesImportOptions` |  | All | How IGES files are opened |
| `IGESStudy` |  | All | Tell what an IGES file holds: kinds, levels and hidden entries |
| `ImportAnnotationStyles` |  | All | Bring annotation styles in from another file |
| `ImportHatchPatterns` | HatchImport | All | Add hatch patterns from a pattern file (.pat) |
| `ImportLayoutUserText` |  | All | Read the words of layouts from a CSV file with the columns Layout, Key and Value |
| `ImportMaterial` |  | All | Bring in a material file (.akm) |
| `InfinitePlane` | IP | All | Curves and points where an endless plane meets objects |
| `Insert` | I, InsertBlock | All | Put a block, or a whole file as a block, into the model |
| `InsertControlPoint` |  | All | Add a control point to a curve, or a row of them to a surface, where you pick |
| `InsertEdge` |  | Model | Put rows of edges into a SubD or mesh |
| `InsertEditPoint` |  | All | Add an edit point to a curve or surface where you pick (the shape stays) |
| `InsertField` | TextField | All | Add a fact that keeps itself up to date to a text: a date, a page number, a scale, the area of an object |
| `InsertKink` |  | All | Put a kink-ready point in a curve: a full knot where you pick (the shape stays) |
| `InsertKnot` |  | All | Add a knot to a curve or surface where you pick (the shape stays) |
| `InsertLineIntoCrv` |  | All | Replace a stretch of a curve by a straight line |
| `InsertPoint` |  | Model | New points and edges where you click on a SubD or mesh |
| `Inset` |  | Model | A smaller copy of faces inside them, joined to their sides |
| `InterpCrv` | Interp | All | Smooth curve through points: Degree, Knots, StartTangent, EndTangent, AutoClose, PersistentClose, Close, Sharp, Undo |
| `InterpCrvOnSrf` |  | All | A smooth curve through points, lying on a surface (Closed) |
| `Intersect` |  | All | Curves and points where objects meet |
| `IntersectSelf` |  | All | Points where curves cross themselves |
| `IntersectTwoSets` |  | All | Curves and points where objects of one set meet the other |
| `Invert` | SelInvert | All | Select everything visible that is not selected, and deselect the rest |
| `Isolate` |  | All | Hide everything except the chosen objects (Unisolate brings it back) |
| `IsolateLock` |  | All | Lock everything except the chosen objects (UnisolateLock frees it) |
| `Isometric` |  | All | A parallel isometric view from SW, SE, NE or NW |
| `Join` | J | All | Join curves or surfaces that touch |
| `JoinCopy` |  | All | Join copies of objects and keep the ones you picked |
| `JoinEdge` |  | All | Join surfaces whose edges are further apart than the usual tolerance |
| `Layer` | La | All | Make a layer current, creating it if needed |
| `LayerBook` |  | All | Leaf through the layers, showing one at a time |
| `LayerState` |  | All | Save the settings of every layer under a name, and bring them back |
| `LayoutUserText` |  | All | Words kept with a layout: Title, DrawingNo, Revision ... or any of your own. Texts read them with %<LayoutUserText("Title")>% |
| `Leader` | Ld | All | Arrow with a note |
| `Length` | Len | All | Length of curves or edges |
| `Level` | Storey | BIM | Put objects on a building level |
| `LightProperties` |  | Model | Change lights: on or off, strength, colour, rim |
| `LimitReferenceModel` |  | All | Show only the part of attached files and linked blocks that lies in a box, to keep big ones light |
| `Line` | L | All | Straight line: two points, or BothSides, Vertical, Angled, Bisector, Perpendicular, Tangent, Normal, FourPoint or Extension |
| `LinearLight` |  | Model | A line that shines, such as a tube or an LED strip |
| `Lines` |  | All | Separate straight lines, each starting where the last ended: Close, Undo. Esc keeps what is drawn |
| `LineThroughPt` |  | All | Best-fit line through point objects |
| `Linetype` |  | All | Make or change a linetype: dash, gap, dash, gap ... in mm (0 is a dot) |
| `List` |  | All | Everything about the geometry: degrees, control points, knots, weights, trims |
| `Lock` |  | All | Lock objects: you still see and snap to them, but cannot pick them (Name= keeps them as a set for UnlockNamed) |
| `LockSwap` |  | All | Lock what is free and free what is locked |
| `LockViewport` |  | All | Stop the active view from being turned, moved or zoomed |
| `Loft` |  | Model | Surface over curves in the order picked: Style Normal, Loose, Tight, Straight or Uniform; Closed comes back to the first curve, CapEnds fills flat ends |
| `Maelstrom` |  | All | Swirl objects in a spiral about a centre |
| `Make2D` | M2D | Draft | Flat line drawing of objects as seen in a view, with hidden lines, on its own layers |
| `MakeHole` |  | Model | Cut flat closed curves into a surface, polysurface or solid as holes (BothSides, DeleteInput, Direction=Curve, CPlane or two Points) |
| `MakeNonPeriodic` |  | All | Give closed smooth curves and surfaces a fixed start that can be kinked (the shape stays) |
| `MakePeriodic` |  | All | Make closed curves and surfaces smooth all the way round |
| `MakeSubDFriendly` |  | Model | Rebuild curves as SubD edges run, for lofts and sweeps that fit exactly |
| `MakeUniform` |  | All | Give curves and surfaces evenly spaced knots, keeping their control points |
| `MakeUniformUV` |  | All | Give surfaces evenly spaced knots in one direction, keeping their control points |
| `MappingWidget` |  | All | Show the handles of the selected objects' texture mapping |
| `MappingWidgetOff` |  | All | Hide the texture mapping handles |
| `MarkFoci` |  | All | Points at the foci of ellipses, parabolas and hyperbolas |
| `Match` |  | All | Change the end of a curve so it carries on from another curve or edge (Join, or Merge into one curve) |
| `MatchAnnotation` |  | All | Give text and dimensions the style and settings of another |
| `MatchCrvDir` |  | All | Make curves run the same way as a reference curve |
| `MatchHatch` |  | All | Give hatches the pattern, scale, rotation and colours of another |
| `MatchLayer` |  | All | Move objects to the layer of another object |
| `MatchMapping` |  | All | Give objects the texture mapping of another object |
| `MatchMeshEdge` |  | All | Close gaps between open mesh edges that lie near each other |
| `MatchProperties` |  | All | Give objects the layer, colour, line style, material, mapping and hatch of another object; switch off what is not to be copied |
| `MatchSrf` |  | All | Change a surface near an untrimmed edge so it meets another surface's edge, or a chain of edges |
| `Material` |  | All | Set the material of objects |
| `MaterialByLayer` |  | All | Objects take the material of their layer |
| `MaterialByParent` |  | All | Parts of a block take the material given to the block |
| `MaterialFromPictures` |  | All | Make a material from a set of pictures; their names say what each is for (colour, roughness, normal ...) |
| `Materials` |  | All | The document's materials and the built-in ones (opens the panel in the app) |
| `Maximize` |  | All | Show the active view alone, or all four again |
| `MaxViewport` |  | All | Show the active view alone, or all four again |
| `Merge2MeshFaces` |  | All | Merge two mesh triangles that share an edge into one quad |
| `MergeAllCoplanarFaces` | MergeAllFaces | Model | Merge every pair of neighbouring faces that lie in one plane |
| `MergeAllEdges` |  | All | Merge every run of edges that meet smoothly, so polysurfaces have fewer edges |
| `MergeCoplanarFace` | MergeFace | Model | Make neighbouring faces that lie in one plane a single face |
| `MergeCrv` | MergeCurves | All | Make touching curves one curve without joints |
| `MergeEdge` |  | All | Merge an edge with those that run smoothly on from it |
| `MergeFaces` |  | Model | Make picked faces that lie on one surface, flat or round, a single face |
| `MergeSrf` |  | All | Make two untrimmed surfaces that share an edge into one surface |
| `Mesh` | M2 | All | Make a mesh from surfaces, polysurfaces and solids |
| `MeshBooleanDifference` |  | All | Cut the volume of closed meshes away from others |
| `MeshBooleanIntersection` |  | All | Keep only what two sets of closed meshes share |
| `MeshBooleanSplit` |  | All | Divide closed meshes into the parts inside and outside of others |
| `MeshBooleanUnion` |  | All | Join closed meshes that overlap into one |
| `MeshBox` |  | All | Box as a mesh, with a chosen number of faces each way |
| `MeshCone` |  | All | Cone as a mesh |
| `MeshCylinder` |  | All | Cylinder as a mesh |
| `MeshDoctor` |  | Model | Find what is wrong with a mesh (holes, pinched edges, spikes, crossing faces) and mend it |
| `MeshEllipsoid` |  | All | Ellipsoid as a mesh, by its centre and three radii |
| `MeshFromLines` |  | All | Mesh from a net of lines: every loop of 3 or 4 lines becomes a face |
| `MeshFromPoints` | Delaunay | All | Triangle mesh through points, seen square to the construction plane |
| `MeshIntersect` |  | All | Curves where meshes and surfaces cross |
| `MeshOutline` |  | All | Outline of meshes as seen in the view, drawn on the construction plane |
| `MeshPatch` |  | All | Mesh through points and curves; a closed curve can be the border |
| `MeshPlane` |  | All | Flat mesh between two corners |
| `MeshPolyline` |  | All | Fill closed polylines with a mesh |
| `MeshRepair` |  | All | Check and mend meshes: bad and double faces, gaps, holes, faces the wrong way round |
| `MeshSelfIntersect` |  | All | Curves where a mesh passes through itself |
| `MeshSphere` |  | All | Sphere as a mesh, by rings or by even quads |
| `MeshSplit` |  | All | Cut meshes into pieces where other meshes, surfaces or curves (seen from above) pass through them |
| `MeshToNURB` | MeshToBrep | All | Turn meshes into polysurfaces with flat faces, or solids when closed |
| `MeshTorus` |  | All | Torus as a mesh |
| `MeshTrim` |  | All | Cut meshes with others (or curves, seen from above) and take away the piece you click |
| `MeshTruncatedCone` |  | All | Cone with its tip cut off, as a mesh |
| `Mirror` | Mi | All | Mirror objects across a line, an axis, three points or a flat object |
| `MirrorAndWeld` |  | All | Add the mirror image of meshes across a world plane and join the two |
| `MirrorHole` |  | Model | Add a mirror image of a hole across a line |
| `ModelBasepoint` |  | All | The point other files place this one by when it is inserted as a block |
| `ModifyRadius` |  | All | Give circles and arcs another radius |
| `Move` | M | All | Move objects from one point to another |
| `MoveCrv` |  | All | Move one piece of a polyline or joined curve; its neighbours follow |
| `MoveEdge` |  | Model | Move edges of a solid or a joined surface; the faces around them follow (Several; Along keeps to one axis of the construction plane) |
| `MoveExtractedIsocurve` |  | All | Slide a curve taken from a surface to another place on it |
| `MoveFace` |  | Model | Move a face of a solid along its normal (a distance, or from and to Points); the faces around it follow |
| `MoveHole` |  | Model | Move a hole: it closes where it was and opens where you put it |
| `MoveLayout` |  | All | Move a page up or down the list |
| `MoveTargetToObjects` |  | All | Centre the active view on the selected objects |
| `MoveUntrimmedEdge` |  | Model | Move an edge of untrimmed surfaces; the control points further in stay |
| `MoveUntrimmedFace` |  | Model | Move a face of untrimmed surfaces; the control points of its neighbours follow at the joints |
| `MoveUVN` |  | All | Move control points along the curve's or surface's own directions |
| `MultiPipe` |  | Model | One smooth SubD pipe round a network of curves |
| `NamedPosition` |  | All | Remember where objects are under a name, and put them back there |
| `NamedView` |  | All | Save, Restore, Delete or List named views (kept in the file) |
| `NetworkSrf` |  | All | Surface through a network of curves in two directions; with Match=Tangency or Curvature the sides on surface edges blend into them |
| `NewAnnotationStyle` |  | All | Add a ready-made style: millimetres, metres or feet and inches at a drawing scale |
| `NewMaterial` | RenderAddMaterial | All | Make a new render material |
| `NextViewport` |  | All | Make the next view active |
| `NonmanifoldMerge` |  | All | Join surfaces so that more than two may share an edge |
| `NumberingSettings` |  | Structural | Numbering settings: tolerance, separator, holes, name, welds, bolts, reuseOld, beamOrientation, columnOrientation |
| `NumberModified` | Numbering, SteelNumber | Structural | Number every part and assembly that is new or changed |
| `NumberPreview` |  | Structural | Show what numbering would change, without changing it |
| `NumberSelected` |  | Structural | Number the picked parts only |
| `ObjectDisplayQuality` | ApplyMeshSettings | All | How finely the picked surfaces are drawn; File follows the file's DisplayQuality |
| `Offset` | O | All | Offset a flat curve: click the side, with Distance, Loose, Corner, Trim, ThroughPoint, Tolerance, BothSides, Cap and OutputLayer (a typed negative distance goes the other way) |
| `OffsetCrvOnSrf` |  | All | Offset a curve that lies on a surface, across the surface (ThroughPoint; Flip: the other side; Number: several, each as far again) |
| `OffsetMesh` |  | All | Copy meshes at a distance, or thicken them into closed ones |
| `OffsetMultiple` |  | All | Several offsets of flat curves, evenly spaced (Corner: what fills an outside corner) |
| `OffsetNormal` |  | Model | Lift a curve off a surface by a distance |
| `OffsetSrf` |  | Model | Offset surfaces or solids by a distance; Corner=Sharp or Round, BothSides, Solid=Yes gives a surface thickness, DeleteInput |
| `OffsetSubD` |  | Model | A second skin at a distance; closed at the rims when solid |
| `OneLayerOff` |  | All | Hide one layer; FromObject picks the layer by an object |
| `OneLayerOn` |  | All | Show only one layer and hide every other; FromObject picks the layer by an object |
| `OneView` |  | All | Show the active view alone, or all four again |
| `Orient` |  | All | Move, turn and scale objects so two reference points land on two target points |
| `Orient3Pt` |  | All | Move and turn objects so three reference points land on three target points |
| `OrientCrvToEdge` |  | All | Copy a curve onto a surface edge so that it leaves the surface squarely from the edge |
| `OrientOnCrv` |  | All | Move or copy objects onto a curve, turned to follow it |
| `OrientOnSrf` |  | All | Move or copy objects onto a surface, standing on its normal; Rigid=No bends them to follow it |
| `Ortho` |  | All | Turn ortho on or off (F8) |
| `Osnap` |  | All | Turn object snaps on or off |
| `PackTextures` | PackSubDFaces | All | Give every face its own part of the picture |
| `Pan` |  | All | Move the active view Left, Right, Up or Down |
| `Parabola` |  | All | Parabola by vertex, focus and how far it runs out |
| `Parabola3Pt` |  | All | Parabola through three points (PickOrder=MiddleSecond: start, a point on it, end) |
| `Paraboloid` |  | Model | Paraboloid dish by vertex, focus distance and depth (MarkFocus) |
| `Parallel` |  | All | Draw the active perspective view without perspective |
| `Patch` |  | All | Surface fitted through curves, points and meshes; with Tangent=Yes it leaves the surface edges picked tangent to their faces |
| `PatchSingleFace` |  | Model | Close a hole of a mesh one face at a time: pick three or four corners of it |
| `Perspective` |  | All | Draw the active view in perspective |
| `PerspectiveAngle` |  | All | Set the active perspective view's angle in degrees |
| `PerspectiveMatch` |  | All | Turn the camera so the model lies on the picture behind the view: six points of the model, each with its place in the picture |
| `Picture` | PictureFrame | All | Lay a picture (PNG or JPG) in the model, to draw over or to show |
| `Pipe` |  | Model | Round pipe along a curve, by radius or Diameter; EndRadius, WallThickness, Cap=None, Flat or Round |
| `PlaceHole` |  | Model | Place a closed curve on a surface as a hole, by its base point (Flip mirrors it) |
| `Plan` |  | All | Look straight down on the construction plane |
| `PlanarDifference` |  | All | The first closed flat curve with the others cut away |
| `PlanarIntersection` |  | All | Outline of the area that closed flat curves share |
| `PlanarMesh` |  | All | Fill flat closed curves with a mesh; curves inside others become holes |
| `PlanarSrf` | PSrf | Model | Flat surface from flat curves that close, each by itself or several end to end; inner curves become holes |
| `PlanarUnion` |  | All | Outline of closed flat curves merged together |
| `Plane` |  | Model | Rectangular flat surface: two corners, or 3Point, Vertical, Center or EdgeMidpoint |
| `PlaneThroughPt` |  | All | Best-fit flat surface through point objects |
| `Point` | Pt | All | Place a point object |
| `PointCloud` |  | All | Gather points, and the vertices of meshes, into one point cloud |
| `PointCloudContour` |  | All | Curves or points through a point cloud at even spacing |
| `PointCloudSection` |  | All | Curves or points where a vertical plane passes a point cloud |
| `PointDeviation` |  | All | How far points are from a surface, curve or mesh |
| `PointGrid` |  | All | Grid of point objects on the construction plane |
| `PointLight` |  | Model | A light that shines all round |
| `Points` |  | All | Place several point objects, one per click. Esc keeps those placed |
| `PointsFromUV` |  | Model | Points on a surface at U and V values |
| `PointsOff` |  | All | Hide control points (F11) |
| `PointsOn` |  | All | Show control points of the selected curves and surfaces (F10) |
| `Polygon` | Pol | All | Regular polygon: by centre (Circumscribed or not), by one Edge, or a Star |
| `PolygonCount` |  | All | Count the mesh faces of objects, or of the shading of surfaces |
| `Polyline` | PL, Pline | All | Connected straight segments: Close, Undo, PersistentClose |
| `PolylineOnMesh` |  | All | Polyline that lies on a mesh, by clicking points on it |
| `PrevViewport` |  | All | Make the previous view active |
| `Project` |  | All | Project curves and points onto surfaces or meshes along the construction plane normal, or two points (Direction); Loose, DeleteInput, OutputLayer |
| `ProjectToCPlane` |  | All | Flatten objects onto the construction plane |
| `Pull` |  | All | Pull curves and points onto a surface along its normals (Loose, DeleteInput, OutputLayer) |
| `Purge` |  | All | Delete blocks, layers, materials, styles and linetypes nothing uses |
| `PurgeLayers` |  | All | Delete layers that have no objects on them |
| `PurgeRefObjects` |  | All | Take out blocks linked to files that nothing uses |
| `PushPull` | ExtrudeFace | Model | Pull a flat face out to add to a solid, or push it in to cut; Direction=Yes goes along two picked points instead of square to the face |
| `Pyramid` |  | Model | Pyramid on a regular polygon base (Circumscribed, Edge, Star); Solid |
| `QuadrangulateMesh` |  | All | Merge pairs of mesh triangles into quads where they are flat enough |
| `QuadRemesh` |  | All | Even four-sided faces over a mesh, a surface or a solid |
| `Radiate` |  | Model | Make a SubD the same all the way round: one slice of it, repeated |
| `RadiateFind` |  | Model | Find how a SubD goes round by two of its faces, and keep it the same all the way round |
| `Radius` |  | All | Report the radius of a circle or arc, or the radius of curvature at a point |
| `RailRevolve` |  | All | Revolve a profile about an axis with a rail setting its size; Enter at the end of the axis: straight up |
| `ReadEveryIGESEntity` |  | All | Open hidden entries of IGES files too, or not |
| `ReadViewportsFromFile` |  | All | Bring saved views in from another file |
| `Rebuild` |  | All | Rebuild curves or surfaces with a set point count and degree (PointCountV for the other way; DeleteInput) |
| `RebuildCrvNonUniform` |  | All | Rebuild curves with as few control points as a tolerance allows, placed where needed |
| `RebuildEdges` |  | All | Rebuild edge curves from the trims, to repair badly made models |
| `RebuildMesh` |  | All | Strip meshes down to vertices and faces: no colours, texture coordinates or stored shading |
| `RebuildMeshNormals` |  | All | Work the shading of meshes out again from their faces |
| `RebuildUV` |  | All | Rebuild a surface with its own point count in each direction; DeleteInput=No keeps the old one |
| `Rectangle` | Rec, Rect | All | Rectangle: two corners, or 3Point, Vertical, Center, EdgeMidpoint or Rounded |
| `RectangularLight` |  | Model | A panel that shines, such as a window or a softbox |
| `Redo` |  | All | Redo the last undone change |
| `RedoMultiple` |  | All | Redo several undone changes at once |
| `RedoView` |  | All | Go forward to the next view |
| `ReduceMesh` |  | All | Make do with fewer mesh faces, changing the shape as little as possible |
| `ReducePointCloud` |  | All | Thin a point cloud out evenly |
| `ReducePolyline` |  | All | Remove polyline corners that lie within a tolerance of a straight run |
| `RefitTrim` |  | All | Rebuild a surface so a trim edge that crosses it becomes an untrimmed edge |
| `Reflect` |  | Model | Make a SubD the same on both sides of a plane |
| `RefreshAllTextures` |  | All | Read the pictures from their files again, after they were changed in another program |
| `ReleaseFromCage` |  | Model | Let objects go from the cage that bends them; they keep their shape |
| `RemapCPlane` |  | All | Turn objects from one view's construction plane to another's |
| `RememberCopyOptions` |  | All | Keep Copy=Yes or Copy=No from one use of a command to the next |
| `RemoveAllNakedMicroEdges` |  | All | Take very small open edges out of surfaces and polysurfaces |
| `RemoveControlPoint` |  | All | Take out the control point (on a surface the row) nearest a point; the shape changes a little |
| `RemoveCrease` |  | Model | Make sharp edges of a SubD or a mesh smooth again |
| `RemoveDecal` |  | All | Take decals off objects (0 = all of them) |
| `RemoveFaceMaterials` |  | All | Take away the materials given to single faces |
| `RemoveFromBlock` |  | All | While editing a block in place, take objects out of it; they stay in the model |
| `RemoveFromGroup` |  | All | Take objects out of their outermost group, leaving the rest of it (Copy leaves them in and takes copies out) |
| `RemoveGuide` |  | All | Take away guide lines |
| `RemoveKnot` |  | All | Remove the knot of a curve or surface nearest a point |
| `RemoveMappingChannel` |  | All | Take a mapping channel off objects (0 = all of them) |
| `RemoveMicroEdges` |  | All | Take edges and slivers of faces out that are too small to matter, and close up behind them |
| `RemoveMultiKnot` |  | All | Bring repeated knots down to one; where they are not a kink the shape stays |
| `RemovePerFaceColors` |  | All | Take single face colours off meshes |
| `RemoveSymmetry` |  | Model | Let the sides of a SubD made alike by Reflect or Radiate differ again |
| `RenameBlock` |  | All | Give a block another name |
| `RenameHatchPattern` |  | All | Give a hatch pattern of this file another name |
| `RenameLayout` |  | All | Give a page another name |
| `RenderAssignMaterialToLayer` | AssignMaterialToLayer | All | Give a layer a render material: objects by layer show it |
| `RenderAssignMaterialToLayersOfObjects` |  | All | Give the layers of the picked objects a render material |
| `RenderAssignMaterialToObjects` | AssignMaterial, RenderMaterial | All | Give objects a render material (see Materials for the list) |
| `RenderMergeIdenticalMaterials` |  | All | Merge materials that look exactly alike |
| `RenderReportImageFiles` |  | All | List the pictures the materials use |
| `RenderReportMissingImageFiles` |  | All | List pictures that can't be found |
| `RenderSettings` |  | Model | Size and quality of pictures made with Render |
| `RepairSubD` |  | Model | Join stray points, drop bad faces and turn faces the same way |
| `Reparameterize` |  | All | Set the parameter range (domain) of curves and surfaces |
| `Repeat` |  | All | Run the last command again |
| `ReplaceBlock` |  | All | Swap blocks for another block, in the same places |
| `ReplaceEdge` |  | All | Remove an edge's trim and trim again from its 3D curve (repairs bad trims) |
| `ReplacePicture` | RenderReplaceImageFile | All | Use another file for a picture, in every material that shows it |
| `Rescue3dmFile` |  | All | Bring in what can still be read of a damaged Rhino file |
| `RescueBlockOrphans` |  | All | Put blocks that nothing uses into the model, side by side |
| `RevCloud` | RevisionCloud | All | A cloud of arcs round a change, along points you click or a curve |
| `ReverseEstimate` |  | Model | Say what a tolerance asks of a mesh: patches, control points and grid |
| `Revolve` | Rev | Model | Revolve curves around an axis, by an angle or FullCircle; StartAngle; Enter at the end of the axis: straight up |
| `RevolvedHole` |  | Model | Revolve a profile round its axis and sink it into a surface as a hole |
| `Rib` |  | Model | Thicken flat curves into ribs that run into a solid |
| `Ribbon` |  | All | A flat strip from a curve and its offset: a distance, or a point it goes through (BothSides for one each way) |
| `RibbonOffset` |  | Model | Offset a flat closed curve and fill the strip between with a surface |
| `Rotate` | Ro | All | Rotate objects about a centre on the construction plane |
| `Rotate3D` |  | All | Rotate objects about any axis in space |
| `RotateCamera` |  | All | Turn the camera Left, Right, Up or Down by some degrees |
| `RotateHole` |  | Model | Turn a hole round a centre point, about its own direction |
| `RotateView` |  | All | Turn the active view Left, Right, Up or Down by some degrees |
| `RoundHole` |  | Model | Drill round holes into a surface, polysurface or solid (Diameter, DrillPointAngle, Direction=Normal, CPlane or two Points) |
| `SaveAnnotationStyle` |  | All | Make a new annotation style from a text or dimension as it is |
| `Scale` | Sc, Scale3D | All | Scale objects equally in all three directions |
| `Scale1D` |  | All | Scale objects in one direction, any direction; a factor of 0 flattens them |
| `Scale2D` |  | All | Scale objects in the construction plane's x and y, not in its height |
| `ScaleByPlane` |  | All | Scale objects by different amounts along the two directions of a plane |
| `ScaleNU` |  | All | Scale objects by different factors in x, y and z |
| `ScalePositions` |  | All | Spread objects out or draw them together without changing their size |
| `ScaleTextHeight` |  | All | Make text larger or smaller by a factor, where it stands |
| `Scene` |  | All | Save, Update, Restore, Next, Previous, Play, Rename, Delete or List scenes: the camera, hidden objects, layers, clipping planes, display mode and sun under one name |
| `Scenes` |  | All | Show the Scenes panel |
| `Schedule` | BOQ | All | Quantity schedule by class, level and material |
| `SculptStroke` |  | All | One sculpt brush stroke over a mesh, along points on or near it (Clay, Move, Inflate, Smooth and the other brushes) |
| `Section` | Contour1 | All | Section curves where a vertical plane through a line cuts objects (Several: a line after line); ExtendSection=No stops at the line's ends |
| `SectionStyleSource` |  | Model | Take objects' section style from their layer or from the clipping plane |
| `SectionZ` | Level cut | All | Plan cut: section curves at a height above the construction plane |
| `SelAll` |  | All | Select every visible object |
| `SelAnnotation` |  | All | Select all text, dimensions, leaders and hatches |
| `SelAnnotationStyle` | SelDimStyle | All | Select everything drawn with an annotation style |
| `SelBadObjects` |  | All | Select every object whose geometry is not valid |
| `SelBlockInstance` |  | All | Select every block |
| `SelBlockInstanceNamed` |  | All | Select every use of one block |
| `SelBoundary` |  | All | Select objects inside a closed flat curve, seen along the curve's plane normal |
| `SelBox` |  | All | Select objects in a box given by two opposite corners (SelectionMode) |
| `SelCaptives` |  | Model | Select the objects that a control bends |
| `SelChain` |  | All | Select curves that join end to end with a picked curve (ChainContinuity) |
| `SelChildren` |  | All | Select the objects made with history from the selected ones |
| `SelClippingPlane` |  | All | Select every clipping plane |
| `SelClippingPlaneInViewport` |  | Model | Select the clipping planes that cut the view being worked in |
| `SelClosedCrv` |  | All | Select all closed curves |
| `SelClosedMesh` |  | All | Select all closed meshes |
| `SelClosedPolysrf` |  | All | Select all closed polysurfaces (solids) |
| `SelClosedSrf` |  | All | Select all single surfaces that close on themselves (sphere, torus ...) |
| `SelClosedSubD` |  | All | Select SubD objects without openings |
| `SelColor` |  | All | Select objects shown in a colour (#rrggbb) |
| `SelConnectedMeshFaces` |  | All | Pick the mesh faces around one, as far as the mesh bends less than an angle |
| `SelControls` |  | Model | Select every cage and control that bends something |
| `SelCrv` |  | All | Select all curves |
| `SelDetail` |  | All | Select every detail on the page |
| `SelDim` |  | All | Select all dimensions |
| `SelDimAngular` |  | All | Select all angle dimensions |
| `SelDimCentermark` |  | All | Select all centre marks |
| `SelDimLinear` |  | All | Select all linear and aligned dimensions |
| `SelDimOrdinate` |  | All | Select all ordinate dimensions |
| `SelDimOverride` |  | All | Select text and dimensions with settings of their own |
| `SelDimRadial` |  | All | Select all radius and diameter dimensions |
| `SelDimTextOverride` |  | All | Select dimensions whose figure was replaced by words |
| `SelDot` |  | All | Select all dots |
| `SelDup` |  | All | Select copies that sit exactly on another object (the first of each stays unselected) |
| `SelDupAll` |  | All | Select every object that has an exact copy, including the first |
| `Select` |  | All | Pick objects and leave them selected, for scripts |
| `SelectionFilter` |  | All | Turn the selection filter on or off |
| `SelectionFilterEdges` |  | All | Allow or stop picking edges |
| `SelectionFilterEnable` |  | All | Turn the selection filter on or off |
| `SelectionFilterFaces` |  | All | Allow or stop picking faces |
| `SelectionFilterToggle` |  | All | Turn the selection filter on or off |
| `SelEdgeLoop` |  | Model | Pick the edges that go on from an edge, end to end |
| `SelEdgeRing` |  | Model | Pick the edges that lie beside an edge, face after face |
| `SelExtrusion` |  | All | Select objects that are extrusions: one outline pushed along a line |
| `SelFaceLoop` |  | Model | Pick the row of faces that an edge crosses |
| `SelFacesToBoundary` |  | Model | Pick the faces on one side of a row of edges |
| `SelFontUse` |  | All | Select dimensions and text that use a font |
| `SelGroup` |  | All | Select the objects in a group, by name (wildcards * and ?) |
| `SelHatch` |  | All | Select all hatches |
| `SelID` |  | All | Select an object by its number |
| `SelKey` |  | All | Select objects that have a user text key |
| `SelKeyValue` |  | All | Select objects whose user text key has a value (wildcards allowed) |
| `SelLast` |  | All | Select what the last command made or changed |
| `SelLayer` |  | All | Select every object on a layer |
| `SelLayerNumber` |  | All | Select objects on a layer by its place in the list |
| `SelLeader` |  | All | Select all leaders |
| `SelLight` |  | Model | Select all lights |
| `SelLine` |  | All | Select all single straight lines |
| `SelLinetype` |  | All | Select objects drawn with a linetype |
| `SelMaterialName` |  | All | Select objects by the name of their render material |
| `SelMesh` |  | All | Select all meshes |
| `SelMeshEdges` |  | All | Pick mesh edges: unwelded, open, or bent more than an angle |
| `SelMeshFacesByArea` |  | All | Pick mesh faces with an area in a range |
| `SelMeshFacesByAspectRatio` |  | All | Pick mesh faces that are long and thin |
| `SelMeshFacesByDraftAngle` |  | All | Pick mesh faces by their slope to the construction plane |
| `SelMeshFacesByEdgeLength` |  | All | Pick mesh faces with an edge length in a range |
| `SelMeshPart` |  | All | Pick the part of a mesh around a face, up to its unwelded edges |
| `SelMirroredBlocks` |  | All | Select blocks that are mirrored |
| `SelNakedMeshEdgePt` |  | All | Pick the vertices along the open edges of meshes |
| `SelName` |  | All | Select objects by name; * and ? work as wildcards |
| `SelNone` |  | All | Clear the selection |
| `SelNonManifold` |  | All | Select objects with an edge shared by more than two surfaces |
| `SelObjectsWithHistory` |  | All | Select objects that follow the ones they were made from |
| `SelOpenCrv` |  | All | Select all open curves |
| `SelOpenMesh` |  | All | Select all meshes with open edges |
| `SelOpenPolysrf` |  | All | Select all open polysurfaces |
| `SelOpenSrf` |  | All | Select all single surfaces with open edges |
| `SelOpenSubD` |  | All | Select SubD objects with openings |
| `SelParents` |  | All | Select the inputs the selected objects were made from (with history) |
| `SelPicture` |  | All | Select every picture |
| `SelPlanarCrv` |  | All | Select all flat curves |
| `SelPlanarSrf` |  | All | Select all flat single surfaces |
| `SelPolyline` |  | All | Select all polylines (two or more straight segments) |
| `SelPolysrf` |  | All | Select all polysurfaces, open or closed |
| `SelPrev` |  | All | Select again what was selected before the last change of selection |
| `SelPt` |  | All | Select all point objects |
| `SelPtCloud` |  | All | Select all point clouds |
| `SelRenderColor` |  | All | Select objects whose material has a colour (#rrggbb or r,g,b) |
| `SelSelfIntersectingCrv` |  | All | Select curves that cross themselves |
| `SelShortCrv` |  | All | Select curves shorter than a length |
| `SelSmall` |  | All | Select objects whose bounding box is smaller than a size |
| `SelSrf` |  | All | Select all single surfaces |
| `SelSubD` |  | All | Select all SubD objects |
| `SelSubDEdges` |  | Model | Pick the sharp, smooth or open edges of SubD objects |
| `SelSubDFriendlyCrv` |  | All | Select curves that run as SubD edges do |
| `SelTable` |  | All | Select all tables |
| `SelText` |  | All | Select all text |
| `SelTrimmedSrf` |  | All | Select all trimmed single surfaces |
| `SelUntrimmedSrf` |  | All | Select all untrimmed single surfaces |
| `SelValue` |  | All | Select objects that have a user text value (wildcards allowed) |
| `SelVisible` |  | All | Select every visible object |
| `SelVolumeObject` |  | All | Select objects in closed solids (SelectionMode) |
| `SelVolumePipe` |  | All | Select objects inside a pipe round a curve, or touching it |
| `SelVolumeSphere` |  | All | Select objects in a sphere (SelectionMode) |
| `SendBackward` |  | All | Draw flat objects one step further to the back |
| `SendToBack` |  | All | Draw flat objects under all others |
| `SetActiveViewport` |  | All | Make a view active by its name |
| `SetAnnotationStyle` |  | All | Change one setting of an annotation style; everything drawn with it follows |
| `SetCurrentAnnotationStyle` | SetCurrentDimStyle | All | Choose the style new text and dimensions get |
| `SetCustomLinetype` |  | All | Give objects a dash pattern of their own: dash, gap, dash, gap in mm |
| `SetDimensionLayer` |  | All | Put new dimensions on one layer, whichever is current |
| `SetDisplayMode` |  | All | Wireframe, Shaded or Rendered for the active view |
| `SetDocumentUserText` |  | All | Keep a key and a value with the document |
| `SetFlythroughAnimation` |  | Model | An animation that flies along a curve, looking ahead |
| `SetGroupName` |  | All | Rename the outermost group of an object |
| `SetIgesLayerLevelMap` |  | All | Give each level of an IGES file a layer of its own, or not |
| `SetLayerLinetype` |  | All | Set the linetype of the layers objects are on |
| `SetLayerSectionStyle` |  | Model | How the objects of a layer look where a clipping plane cuts them |
| `SetLayerToObject` |  | All | Make the layer of an object the current layer |
| `SetLayout` | SetActiveLayout | All | Go to a layout by name or number, or back to the model |
| `SetLinetype` |  | All | Give objects a linetype of their own (ByLayer takes it off) |
| `SetLinetypeScale` |  | All | Scale of every linetype pattern in the model views |
| `SetMaterial` |  | All | Change one setting of a material by typing it |
| `SetMaterialTexture` |  | All | Put a picture or a pattern in one of a material's texture slots |
| `SetMaximizedViewport` |  | All | Show one view alone, by its name |
| `SetMeshSurfaceParameters` |  | All | Give a mesh the texture coordinates of the surface it lies on |
| `SetName` | Name | All | Name an object |
| `SetObjectDisplayMode` |  | All | Show some objects their own way in every view |
| `SetObjectLinetypeScale` |  | All | Make the dashes of some objects longer or shorter |
| `SetObjectName` |  | All | Give objects a name |
| `SetOneDaySunAnimation` |  | Model | An animation of the shadows through one day; Sun says where on Earth |
| `SetOrtho` |  | All | Turn ortho on or off (F8) |
| `SetPathAnimation` |  | Model | An animation with the camera on one curve, looking at a point that goes along another |
| `SetPerFaceColorByFacePack` |  | All | Give each flat group of mesh faces its own colour |
| `SetPrintColor` |  | All | Give objects a print colour of their own (ByLayer takes it off) |
| `SetPrintWidth` |  | All | Give objects a print width of their own (ByLayer takes it off) |
| `SetPt` | SetPoints | All | Line objects up on a point in X, Y and/or Z. Curves and single surfaces flatten onto it, others move by their centre |
| `SetSeasonalSunAnimation` |  | Model | An animation of the shadows at one hour through the year; Sun says where on Earth |
| `SetSectionStyle` |  | Model | How objects look where a clipping plane cuts them |
| `SetSnap` |  | All | Turn grid snap on or off |
| `SetSurfaceTangent` |  | All | Set the direction a surface leaves one of its untrimmed edges |
| `SetText` | EditText, TextEdit, RTextEdit, RLeaderEdit | All | Change the words of text, a dimension or a leader (<> is the measurement) |
| `SetTextureOption` |  | All | Change one setting of a texture in a material by typing it |
| `SetTurntableAnimation` |  | Model | An animation that goes once round the model |
| `SetUserText` | UserText | All | Attach a key and value to objects (for schedules and product links) |
| `SetView` |  | All | Look from Top, Bottom, Left, Right, Front, Back or Perspective |
| `SetViewFocusDistance` |  | Model | Keep pictures sharp at a point, and let the rest blur |
| `Shade` |  | All | Turn shading in the active view on or off |
| `Shear` |  | All | Slant objects: the reference line tips over by an angle and the objects lean with it |
| `Sheet` | NewSheet | All | New drawing sheet with views of the selection (or everything) and a title block |
| `Shell` |  | Model | Hollow a solid with a wall of even thickness; the faces you pick are left open |
| `ShortPath` | Geodesic | Model | Shortest curve between two points on a surface |
| `Show` |  | All | Show every hidden object |
| `ShowDir` |  | All | Show the direction of curves and the normals of surfaces |
| `ShowDirOff` |  | All | Hide the direction arrows |
| `ShowEdges` |  | All | Show naked (open) edges of surfaces and polysurfaces |
| `ShowEdgesOff` |  | All | Hide naked edges |
| `ShowEnds` |  | All | Show where curves end |
| `ShowEndsOff` |  | All | Hide curve ends |
| `ShowInDetail` |  | All | Show again everything hidden in the active detail |
| `ShowLayersInDetail` |  | All | Turn layers on again in the active detail |
| `ShowNamed` |  | All | Show the objects that were hidden under a name |
| `ShowSelected` |  | All | Show some of the hidden objects |
| `ShowSelectedInDetail` |  | All | Show some of the objects hidden in the active detail |
| `ShrinkTrimmedSrf` |  | All | Shrink a trimmed surface's underlying surface to its trims |
| `ShrinkTrimmedSrfToEdge` |  | All | Cut a trimmed surface's underlying surface down to its trim edges |
| `ShrinkWrap` |  | Model | One closed mesh round surfaces, solids, meshes and points, whatever holes or overlaps they have |
| `Silhouette` |  | All | Outline curves of objects as seen in the view |
| `SimplifyCrv` |  | All | Replace curve pieces that are really straight or circular with true lines and arcs |
| `Slab` | Floor | All | Slab from a closed curve, going down from the current level |
| `Slide` |  | Model | Slide edges over the faces beside them |
| `Smash` |  | All | Flatten a surface quickly by laying out its (u, v) lengths |
| `Smooth` |  | All | Even out curves, surfaces, meshes and SubD (each control point or vertex moves towards its neighbours) |
| `Snap` |  | All | Turn grid snap on or off |
| `Snapshots` |  | All | Remember places, hidden objects, layers, colours and materials together under a name, and bring them back |
| `SnapSize` |  | All | Set the grid snap spacing |
| `SnapToOccluded` |  | All | Also snap to points hidden behind surfaces |
| `SoftEditCrv` |  | All | Pull a place on a curve; the curve around it follows less and less |
| `SoftEditSrf` |  | All | Pull a place on a surface; the surface around it follows less and less |
| `SoftMove` |  | All | Move objects with a falloff: those near the point, curve or surface move most |
| `SoftTransform` |  | All | Move, turn or scale objects with a falloff: those near the point change most |
| `Sphere` | Sph | Model | Sphere by centre and radius (or Diameter), through 2Point, 3Point or 4Point, or FitPoints |
| `SphereTangentToThreeSurfaces` |  | Model | Sphere of a radius that touches three surfaces |
| `Spiral` |  | All | Spiral from one radius to another along an axis (a zero-length axis makes a flat one), or AroundCurve |
| `Split` |  | All | Cut curves, surfaces or solids into pieces where cutting objects cross them, or curves at picked Points |
| `SplitByPlane` |  | Model | Cut objects into pieces with a vertical plane through a line |
| `SplitDisjointMesh` |  | All | Make separate meshes of parts that do not touch |
| `SplitEdge` |  | All | Split an edge in two at a point |
| `SplitFace` |  | All | Split one face of a polysurface with curves seen along the construction plane normal, or pulled onto it first (Pull), or with Isocurve along the face's own lines through picked points |
| `SplitMeshEdge` |  | All | Put a vertex on a mesh edge and divide the faces beside it |
| `SplitMeshWithCurve` |  | All | Cut meshes along curves seen square to the construction plane |
| `SplitRefitSurface` | SplitRefitSrf | All | Split a surface with curves and rebuild the parts so the cuts are their own edges |
| `Splop` |  | All | Wrap copies of objects onto a surface, sized by a sphere round them and a sphere on the surface |
| `Spotlight` |  | Model | A light that shines in a cone |
| `Squish` |  | All | Flatten a doubly curved surface, keeping its lengths as close as possible |
| `SquishBack` |  | Model | Carry curves and points from a flat pattern back onto the surface it was made from |
| `SquishInfo` |  | Model | How much a flat pattern was stretched and squeezed |
| `SrfControlPtGrid` |  | All | A surface whose control points are a grid of points, given row by row |
| `SrfPt` |  | All | Surface from 3 or 4 corner points |
| `SrfPtGrid` |  | All | A surface through a grid of points, given row by row |
| `SrfSeam` |  | All | Move the seam of a closed surface (the shape stays) |
| `SteelAutoConnect` | AutoConnection | Structural | Connect the open ends of beams: end plate on columns, shear plate on beams, splice in line |
| `SteelBeam` | SBeam | Structural | Steel beam between two points |
| `SteelBolt` | SBolt | Structural | Bolt group: the part to bolt to, the parts bolted, the first position and the direction |
| `SteelBrace` | SBrace | Structural | Steel brace between two points (middle of the section on the points) |
| `SteelChamfer` | ChamferPlate | Structural | Chamfer a plate's corner |
| `SteelColumn` | SColumn | Structural | Steel column: pick its place; top and bottom levels are options |
| `SteelCombine` |  | Structural | Make two members in line into one |
| `SteelComponents` |  | Structural | List the components and their numbers |
| `SteelConnect` | SConnect | Structural | Connection component by number: main part, then secondaries. Set=tp:12;rows:3 |
| `SteelCreateDrawings` | CreateDrawings | Structural | Make drawings: W single parts, A assemblies, J connections, G plans and elevations |
| `SteelDeleteDrawings` |  | Structural | Delete drawings by number (locked ones stay) |
| `SteelDetail` | SDetail | Structural | Detail component by number: a part, then a point (1004 base plate, 1003 stiffeners, 1002 cap) |
| `SteelDrawings` | DrawingList, DocumentManager | Structural | List the drawings and whether they are up to date |
| `SteelExplode` |  | Structural | Explode a component into its own plates, bolts and welds |
| `SteelExportDrawings` | ExportDrawings, PrintDrawings | Structural | Write drawings as pdf, dxf or svg. Drawings: all, or numbers like 1,3 |
| `SteelFit` | FitPartEnd | Structural | Fit a part's end to a line: the end nearest the line moves to it |
| `SteelGrid` | SGrid | Structural | Grid: X and Y as distances (0 4*6000), Z as levels (0 4000 8000) |
| `SteelIssueDrawings` | IssueDrawings | Structural | Mark drawings as issued, with a revision |
| `SteelLine` | ConstructionLine | Structural | Construction line between two points |
| `SteelLineCut` | LineCut | Structural | Cut a part along a line, removing the side you pick |
| `SteelMakeAssembly` | MakeAssembly | Structural | Join parts to a main part's assembly (as workshop welds) |
| `SteelModify` | SModify | Structural | Change properties of steel objects: SteelModify ids key value |
| `SteelPartCut` | PartCut | Structural | Cut one part with another (its box in the cutter's own axes) |
| `SteelPlate` | SPlate, ContourPlate | Structural | Contour plate: pick its corners |
| `SteelPolyBeam` |  | Structural | A beam through several points |
| `SteelPolygonCut` | PolygonCut | Structural | Cut a polygon out of a part |
| `SteelRemoveCuts` |  | Structural | Remove the hand-made cuts and fittings of parts |
| `SteelReport` | Report | Structural | A list from the model: assembly, assemblyparts, part, material, bolt, weld, connection, drawing. File=list.csv writes it |
| `SteelSplit` |  | Structural | Split a member at a point |
| `SteelSwapEnds` |  | Structural | Swap the start and end of members |
| `SteelWeld` | SWeld | Structural | Weld parts to a main part |
| `STEPTree` |  | All | List the parts and assemblies in a STEP file |
| `StepUnitsAndTolerance` |  | All | Tell the units and the tolerance a STEP file is written in |
| `Stitch` |  | Model | Join two rows of open edges, meeting half way |
| `Stretch` |  | All | Lengthen the part of objects between two points; the rest keeps its shape (Length=Yes: type its new length) |
| `SubCrv` |  | All | Shorten a curve to the piece between two points on it, or a start and a length (Copy keeps the whole one too) |
| `SubDBox` |  | Model | Box as a SubD: rounded, or with sharp edges |
| `SubDCone` |  | Model | Cone as a SubD |
| `SubDCrease` |  | Model | Turn smooth edges of a SubD sharp and sharp ones smooth |
| `SubDCylinder` |  | Model | Cylinder as a SubD |
| `SubDDisplayToggle` |  | Model | Show SubD objects smooth, or as their cage of flat faces |
| `SubDEllipsoid` |  | Model | Ellipsoid as a SubD, by its centre and three radii |
| `SubDExpandEdges` |  | Model | New edges on both sides of the picked ones |
| `SubDivide` |  | Model | Split every face, or the picked ones, into four |
| `SubdivideMesh` |  | All | Divide every mesh face into four, keeping the shape |
| `SubDLoft` |  | Model | A SubD through a row of curves |
| `SubDPlane` |  | Model | Flat SubD between two corners |
| `SubDSphere` |  | Model | Sphere as a SubD |
| `SubDSpinEdge` |  | Model | Turn an edge between two faces on by one corner |
| `SubDSweep1` |  | Model | A SubD that carries a section along a rail |
| `SubDSweep2` |  | Model | A SubD that carries a section along two rails |
| `SubDTorus` |  | Model | Torus as a SubD |
| `SubDTruncatedCone` |  | Model | Cone with its tip cut off, as a SubD |
| `SubDUnfriend` |  | Model | Give curves the plain knots of their length again |
| `Sun` |  | Model | The sun: by direction, or by place, day and hour |
| `SurfaceDeviation` |  | Model | Colour a mesh by how far it lies from the surfaces made of it |
| `SwapMeshEdge` |  | All | Turn the edge between two mesh triangles the other way |
| `Sweep1` |  | Model | Surface from one or more cross sections carried along a rail; Frame=Freeform turns with the rail, Frame=Roadlike keeps the sections upright on the construction plane, Point=Yes brings the surface to a point at one end of the rail |
| `Sweep2` |  | All | Surface from cross sections swept along two rails |
| `Symmetrize` |  | All | Mirror one side of meshes over the other, across a world plane |
| `Symmetry` |  | Model | Mirror a curve or a surface so that the two halves join smoothly |
| `SynchronizeCPlanes` |  | All | Use the active view's construction plane in every view |
| `SynchronizeRenderColors` |  | All | Give the materials of objects the colour the objects are drawn in; what has none gets a plain one |
| `SynchronizeViews` |  | All | Give the parallel views the active view's centre and scale |
| `Table` |  | All | A table of words and figures; the first row is its heading |
| `Taper` |  | All | Narrow or widen objects along an axis (Flat: only in the construction plane; Infinite) |
| `Text` | T | All | Place text on the construction plane |
| `TextObject` |  | All | Letters as curves, surfaces or solids |
| `ThicknessAnalysis` |  | Model | Show how thick solids and closed meshes are: red where they are thin. The model is not changed |
| `ThicknessAnalysisOff` |  | Model | Take away the colours of ThicknessAnalysis |
| `TitleBlock` | Title | All | Fill in a title block field for every drawing sheet and layout |
| `ToggleLeftSidebar` |  | All | Show or hide the tool palette |
| `ToggleRightSidebar` |  | All | Show or hide the side panel |
| `ToNURBS` |  | Model | Turn SubD objects and meshes into surfaces and solids that no cage holds any more |
| `Torus` |  | Model | Ring torus: a ring (2Point, 3Point, Diameter) and a tube radius |
| `ToSubD` |  | Model | Make smooth SubD objects of meshes, surfaces and solids |
| `TriangulateMesh` |  | All | Divide every quad of meshes into two triangles |
| `TriangulateNonPlanarQuads` |  | All | Divide mesh quads that are not flat into two triangles |
| `Trim` | Tr | All | Cut curves or surfaces at cutting objects, or at a line you draw (Line), and remove the picked parts |
| `TruncatedCone` |  | Model | Cone with a flat top on a round base (2Point, 3Point, Diameter); Solid |
| `TruncatedPyramid` |  | Model | Pyramid with a flat top on a regular polygon base |
| `Tube` |  | Model | Hollow cylinder by two radii, or one and WallThickness (2Point, 3Point, Diameter, Vertical, AroundCurve); BothSides |
| `TweenCurves` |  | All | Curves in between two curves |
| `TweenSurfaces` |  | Model | Surfaces in between two surfaces |
| `Twist` |  | All | Twist objects about an axis, more towards the axis end; Infinite=Yes goes on twisting past both ends |
| `Undo` | U | All | Undo the last change |
| `UndoMultiple` |  | All | Undo several changes at once |
| `UndoSelected` |  | All | Take the last change of the picked objects back and leave everything else |
| `UndoView` |  | All | Go back to the previous view |
| `Ungroup` |  | All | Break the outermost group of the picked objects |
| `UngroupAll` |  | All | Remove the picked objects from every group they are in |
| `UnhideEdges` |  | All | Draw the hidden and softened edges again, of the selected objects or of all |
| `UnifyMeshNormals` |  | All | Turn mesh faces so that they all look out the same side |
| `Unisolate` |  | All | Show the objects that Isolate hid |
| `UnisolateLock` |  | All | Unlock the objects that IsolateLock locked |
| `Units` | ChangeUnits | All | Change the file's unit (mm, cm, m, in, ft), keeping sizes or keeping numbers |
| `UnjoinEdge` |  | All | Let the surfaces on both sides of joined edges go |
| `Unlock` |  | All | Unlock every locked object |
| `UnlockNamed` |  | All | Unlock the objects that were locked under a name |
| `UnlockSelected` |  | All | Unlock some of the locked objects |
| `UnpackTextures` |  | All | Every face shows the whole picture again |
| `UnrollSrf` | Unroll, UnrollSrfUV | All | Lay surfaces that unroll without stretching (flat, cylinder, cone, straight lofts) flat on the XY plane, beside them; faces stay joined unless Explode=Yes; Labels=Yes puts the same number on each edge and on its flat copy |
| `Untrim` |  | All | Remove the picked trim of a surface, or all of them (KeepTrimObjects, AllSimilar) |
| `UntrimAll` |  | All | Remove every trim from every face of surfaces and polysurfaces (KeepTrimObjects) |
| `UntrimBorder` |  | Model | Take away one trimmed border of a surface: a hole, or the outside |
| `UntrimHoles` |  | Model | Remove the holes from surfaces (their inner trim boundaries); KeepTrimObjects, MaximumEdgeLength (0: any) |
| `Unweld` |  | All | Make mesh edges sharper than an angle crisp, by giving each face its own vertices |
| `UnweldEdge` |  | All | Make picked mesh edges crisp |
| `UnweldVertex` |  | All | Give each face its own vertex at picked places |
| `Unwrap` |  | All | Cut parts along seams and lay their faces flat for a texture |
| `UpdateAnnotationStyle` |  | All | Give the style of a text or dimension the settings that one has of its own; everything drawn with the style follows |
| `UpdateClippingDrawings` |  | Model | Draw the clipping drawings again after the model changed |
| `UpdateLinkedBlocks` |  | All | Read the files of linked blocks again |
| `UseExtrusions` |  | All | Which kind of object extruding makes |
| `UVEditor` |  | All | Open the editor for unwrapped textures |
| `VariableBlendSrf` |  | Model | Smooth blend between two surfaces with a width that changes along it |
| `VariableChamferSrf` |  | Model | Straight bevel between two surfaces with a width that changes along it |
| `VariableFilletSrf` |  | Model | Round fillet between two surfaces with a radius that changes along it |
| `VariableOffsetSrf` |  | Model | Offset a surface by a different distance at each corner |
| `ViewCaptureToFile` |  | All | Save a picture of the active view as PNG (optionally a size factor) |
| `Volume` | Vol | All | Volume of closed solids |
| `VolumeCentroid` |  | All | Mark the volume centroid of closed solids with a point |
| `VolumeMoments` |  | All | Report volume, centroid, moments of inertia and radii of gyration |
| `Wall` |  | All | Wall along points: thickness centred on the line, from the current level up |
| `Weight` |  | All | Set the weight of control points: more than 1 pulls the shape closer |
| `Weld` |  | All | Smooth over mesh edges flatter than an angle, by sharing their vertices |
| `WeldEdge` |  | All | Smooth over picked mesh edges |
| `WeldVertices` |  | All | Join the vertices at picked places into one |
| `What` | Info | All | Describe objects: what each is, with its length, area or volume and its size |
| `WireCut` |  | Model | Cut solids with a curve, an edge or a line through two points (Line), as with a hot wire; keep every piece, the largest, or the one you Pick; DeleteInput=No keeps the solids as they were |
| `Worksession` |  | All | Show other files behind this one, locked: attach, detach, read again, list |
| `Zebra` |  | All | Zebra stripe analysis in shaded views (Vertical, Thin, Thick or a number of stripes) |
| `ZebraOff` |  | All | Turn zebra stripes off |
| `Zoom` |  | All | Zoom the active view: Extents, All, Selected, In, Out, Factor <n> or Target |
| `ZoomDetail` |  | All | Fit the model in details, at a usual scale |
| `ZoomLens` |  | All | Set the active perspective view's lens length in mm |
| `ZoomNaked` |  | All | Zoom to the naked edges of the selected objects |
| `ZRemesher` |  | All | Remesh to four-sided faces that run along the form and keep its folds |

## Typed while sculpting

| Command | What it does |
|---|---|
| `ShowAll, VisInvert, VisGrow, VisShrink` | Show everything; swap shown and hidden; one ring of faces more or less |
| `DeleteHidden` | Take the hidden faces away |
| `GroupVisible, GroupMasked, AutoGroups, GroupsByNormals [degrees], GroupsByCreases` | Make polygroups |
| `WrapGroups [gap]` | Strokes stay on the polygroup they begin on and close round the others instead of passing through them; again to switch it off |
| `GroupNew [name], GroupPaint n, GroupName n name` | Make a polygroup and paint it; paint more into one; name one |
| `GroupMerge n m ..., GroupHide n, GroupShow n` | Put polygroups into the first one named; hide or show one |
| `GroupLift n` | Raise a polygroup that sinks into others until it rests on them |
| `BrushFalloff Smooth|Sphere|Root|Sharp|Linear|Constant|Own` | How the brush fades from its middle to its rim |
| `Accumulate` | Whether a stroke piles up, or goes no farther than one stamp |
| `AutoMask Part|Group|Rim|Reach` | Keep strokes to the part or polygroup they began on, off open edges, or to what the brush reaches along the surface |
| `PlaneOffset -0.5..0.5` | Lift or lower the plane of the clay, scrape and flatten brushes |
| `SaveBrush name, LoadBrush name, DeleteBrush name` | Keep the brush and its settings under a name |
| `Deform form amount [X|Y|Z]` | Smooth, Relax, Inflate, Polish, PolishByFeatures, Sharpen, Noise, Bend, Twist, Taper or Stretch, -100..100, on all points not masked |
| `SurfaceNoise amount [size]` | Noise over the surface, from the brush's alpha when it has one |
| `SculptNewScreen` | Switch between the sculpt screen and the one before it, until the program is closed |
| `SculptGizmo` | Arrows, rings and boxes that move, turn and size the points not masked |
| `ProjectFrom [distance]` | Take the shape of the other meshes shown, where they lie near |
| `MorphStore, MorphSwitch, MorphDelete` | Keep the shape to switch to or brush back towards (Morph brush) |
| `LayerNew [name], LayerStop, LayerRecord n, LayerStrength n percent, LayerBake n, LayerDelete n` | Detail kept apart, with a strength each |
| `CreaseByAngle [degrees], CreasePG, UnCreaseAll` | Mark edges that stay sharp: by angle, by polygroup borders, or none |
| `MaskClear, MaskAll, MaskInvert, MaskBlur, MaskSharpen, MaskGrow, MaskShrink` | Change the mask |
| `MaskByCavity, MaskBySmoothness, MaskBorders, MaskGroupBorders, MaskCreases` | Make a mask from the shape |
| `SculptThickness [wall], SculptOffset [distance], OffsetPart [distance]` | A wall; the surface moved out or in; only what is not masked moved |
| `Extract [thickness]` | The masked faces copied out as a part of their own, with a wall |
| `FillHole [number] [Smooth, Flat or Bulged], FillMeshHoles, SculptCapFlat` | Close one hole (the longest is 1), or all |
| `SculptCut, DeleteSide [X, Y, Z], Symmetrize [X, Y, Z], MirrorAndWeld [X, Y, Z]` | Cut at a plane; drop a side; mirror one over the other; add the mirror image |
| `Weld, Unweld [degrees, Groups or Creases], SplitToParts` | Join near points; part faces along lines; make each loose part an object |
