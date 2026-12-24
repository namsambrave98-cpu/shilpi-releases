# Rhino command parity

Build order for matching Rhino. Names come from McNeel's public Rhino 8 command reference (A to ShowRenderMesh read from the Rhino 8 list; ShowRenderMesh to Z read from McNeel's Rhino 7 and Rhino 6 lists, which the reader tool could fetch whole, plus the commands McNeel's "New in Rhino 7" and "New in Rhino 8" pages add in that range. A few late-alphabet commands that Rhino 8 dropped may still be listed). Nothing here comes from Rhino's code, help text or icons.

Status: **has** means Akriti has a command of that name (or a Rhino alias). **partial** means a related Akriti command covers part of it. **lacks** means nothing yet. **not applicable** means the command only makes sense inside Rhino itself (its licence, plug-ins, account or website); the note says why, and these are not built. The last column says how the Akriti command was checked: by hand with the mouse in the running app, run in the app from its command line, by an automated test, or not yet tried. A "has" is not a claim that every Rhino option is there.

Totals: 1075 Rhino commands listed. has 1039, partial 0, lacks 13, not applicable 23.

| Group | has | partial | lacks | not applicable |
|---|---|---|---|---|
| P1 surfaces | 97 | 0 | 0 | 0 |
| P2 modelling | 86 | 0 | 0 | 0 |
| everyday work | 368 | 0 | 1 | 0 |
| meshes | 109 | 0 | 0 | 0 |
| SubD | 55 | 0 | 0 | 0 |
| rendering | 79 | 0 | 0 | 0 |
| display and interface | 167 | 0 | 0 | 0 |
| file and settings | 78 | 0 | 1 | 0 |
| hardware (digitizer arms) | 0 | 0 | 11 | 0 |
| not applicable | 0 | 0 | 0 | 23 |

| Rhino command | Priority | Group | Status | Checked | Note |
|---|---|---|---|---|---|
| ApplyCrv | P1 surfaces |  | has | run in the app |  |
| ArraySrf | P1 surfaces |  | has | run in the app |  |
| BlendSrf | P1 surfaces |  | has | tested in app by hand |  |
| Cap | P1 surfaces |  | has | run in the app |  |
| ChamferSrf | P1 surfaces |  | has | run in the app |  |
| ChangeDegree | P1 surfaces |  | has | run in the app |  |
| ConnectSrf | P1 surfaces |  | has | run in the app |  |
| Contour | P1 surfaces |  | has | run in the app |  |
| CreateUVCrv | P1 surfaces |  | has | run in the app |  |
| CurvatureAnalysis | P1 surfaces |  | has | run in the app | missing: one colour scale (radius); no Gaussian or mean styles |
| CurveThroughSrfControlPt | P1 surfaces |  | has | run in the app |  |
| DevLoft | P1 surfaces |  | has | run in the app | missing: no ruling editing; may use only part of a rail |
| DraftAngleAnalysis | P1 surfaces |  | has | tested in app by hand |  |
| Drape | P1 surfaces |  | has | run in the app |  |
| DupBorder | P1 surfaces |  | has | run in the app |  |
| DupEdge | P1 surfaces |  | has | run in the app |  |
| DupFaceBorder | P1 surfaces |  | has | run in the app |  |
| EdgeContinuity | P1 surfaces |  | has | run in the app |  |
| EdgeSrf | P1 surfaces |  | has | run in the app |  |
| EMap | P1 surfaces |  | has | run in the app |  |
| EvaluateUVPt | P1 surfaces |  | has | run in the app |  |
| Explode | P1 surfaces |  | has | run in the app | missing: no option to explode blocks |
| ExtendSrf | P1 surfaces |  | has | run in the app |  |
| ExtractIsocurve | P1 surfaces |  | has | run in the app |  |
| ExtractSrf | P1 surfaces |  | has | tested in app by hand |  |
| ExtrudeCrv | P1 surfaces |  | has | run in the app |  |
| ExtrudeCrvAlongCrv | P1 surfaces |  | has | run in the app |  |
| ExtrudeCrvTapered | P1 surfaces |  | has | run in the app |  |
| ExtrudeCrvToPoint | P1 surfaces |  | has | tested in app by hand |  |
| ExtrudeSrf | P1 surfaces |  | has | run in the app |  |
| ExtrudeSrfAlongCrv | P1 surfaces |  | has | run in the app |  |
| ExtrudeSrfTapered | P1 surfaces |  | has | run in the app |  |
| ExtrudeSrfToPoint | P1 surfaces |  | has | run in the app |  |
| FilletSrf | P1 surfaces |  | has | run in the app |  |
| FilletSrfCrv | P1 surfaces |  | has | run in the app | missing: fixed radius only; no trimming of the surface |
| FilletSrfToRail | P1 surfaces |  | has | run in the app | missing: no trimming or extending of the inputs |
| Fin | P1 surfaces |  | has | tested in app by hand |  |
| FitCurveToSurface | P1 surfaces |  | has | run in the app |  |
| FitSrf | P1 surfaces |  | has | run in the app |  |
| FlattenSrf | P1 surfaces |  | has | run in the app |  |
| Flip | P1 surfaces |  | has | run in the app |  |
| FlowAlongSrf | P1 surfaces |  | has | run in the app | missing: corners are matched by options, not by where the surfaces are clicked; no Plane or ConstrainNormal |
| Heightfield | P1 surfaces |  | has | tested in app by hand |  |
| InsertKnot | P1 surfaces |  | has | run in the app |  |
| InterpCrvOnSrf | P1 surfaces |  | has | run in the app |  |
| Intersect | P1 surfaces |  | has | tested in app by hand |  |
| IntersectTwoSets | P1 surfaces |  | has | run in the app |  |
| Join | P1 surfaces |  | has | run in the app | missing: no tolerance option |
| JoinEdge | P1 surfaces |  | has | run in the app |  |
| Loft | P1 surfaces |  | has | run in the app | missing: no seam step, tangent match at the ends, split at tangents |
| MakeNonPeriodic | P1 surfaces |  | has | run in the app |  |
| MakePeriodic | P1 surfaces |  | has | run in the app |  |
| MatchSrf | P1 surfaces |  | has | tested in app by hand |  |
| MergeAllEdges | P1 surfaces |  | has | run in the app |  |
| MergeEdge | P1 surfaces |  | has | run in the app | missing: merges every edge it can, not one picked edge |
| MergeSrf | P1 surfaces |  | has | run in the app |  |
| NetworkSrf | P1 surfaces |  | has | run in the app |  |
| OffsetSrf | P1 surfaces |  | has | run in the app | missing: no ThroughPoint, Loose, Tolerance or per-face flip; no direction arrows |
| OrientOnSrf | P1 surfaces |  | has | run in the app |  |
| Patch | P1 surfaces |  | has | run in the app |  |
| Pipe | P1 surfaces |  | has | run in the app | missing: one radius only; no start/end radii, Thick, round caps |
| PlanarSrf | P1 surfaces |  | has | run in the app |  |
| Plane | P1 surfaces |  | has | run in the app |  |
| Project | P1 surfaces |  | has | run in the app |  |
| ProjectToCPlane | P1 surfaces |  | has | run in the app |  |
| Pull | P1 surfaces |  | has | run in the app |  |
| RailRevolve | P1 surfaces |  | has | run in the app |  |
| Rebuild | P1 surfaces |  | has | run in the app |  |
| RebuildEdges | P1 surfaces |  | has | run in the app |  |
| RebuildUV | P1 surfaces |  | has | run in the app |  |
| RefitTrim | P1 surfaces |  | has | run in the app | missing: no Degree, EditKnots or Bezier options |
| RemoveKnot | P1 surfaces |  | has | run in the app |  |
| Reparameterize | P1 surfaces |  | has | run in the app |  |
| ReplaceEdge | P1 surfaces |  | has | run in the app |  |
| Revolve | P1 surfaces |  | has | run in the app | missing: full turn only by axis points; no start/end angle, Deformable |
| Ribbon | P1 surfaces |  | has | run in the app |  |
| Section | P1 surfaces |  | has | run in the app | missing: vertical planes only |
| SetSurfaceTangent | P1 surfaces |  | has | run in the app |  |
| ShowEdges | P1 surfaces |  | has | tested in app by hand |  |
| ShrinkTrimmedSrf | P1 surfaces |  | has | run in the app |  |
| ShrinkTrimmedSrfToEdge | P1 surfaces |  | has | run in the app |  |
| Silhouette | P1 surfaces |  | has | run in the app | missing: seen along the construction plane, not the active view |
| Smash | P1 surfaces |  | has | run in the app |  |
| Split | P1 surfaces |  | has | run in the app |  |
| SplitEdge | P1 surfaces |  | has | run in the app |  |
| SplitFace | P1 surfaces |  | has | tested in app by hand |  |
| Squish | P1 surfaces |  | has | run in the app |  |
| SrfControlPtGrid | P1 surfaces |  | has | run in the app |  |
| SrfPt | P1 surfaces |  | has | run in the app |  |
| SrfPtGrid | P1 surfaces |  | has | run in the app |  |
| Sweep1 | P1 surfaces |  | has | run in the app | missing: no seam step, points at the ends, align with a surface, rebuild; Roadlike uses the construction plane only |
| Sweep2 | P1 surfaces |  | has | tested in app by hand |  |
| Trim | P1 surfaces |  | has | tested in app by hand |  |
| UnrollSrf | P1 surfaces |  | has | tested in app by hand |  |
| Untrim | P1 surfaces |  | has | run in the app |  |
| UntrimAll | P1 surfaces |  | has | run in the app |  |
| Zebra | P1 surfaces |  | has | tested in app by hand |  |
| Align | P2 modelling |  | has | run in the app | missing: no Concentric option |
| Angle | P2 modelling |  | has | run in the app |  |
| Arc | P2 modelling |  | has | run in the app | missing: three points only; no centre-start-end or tangent options |
| ArcBlend | P2 modelling |  | has | run in the app |  |
| Area | P2 modelling |  | has | run in the app |  |
| Array | P2 modelling |  | has | automated test |  |
| ArrayCrv | P2 modelling |  | has | run in the app | missing: number of items only; no spacing by distance |
| ArrayLinear | P2 modelling |  | has | run in the app | missing: no ArrayRect 3D grid |
| ArrayPolar | P2 modelling |  | has | run in the app |  |
| Bend | P2 modelling |  | has | run in the app | missing: no PreserveStructure |
| BlendCrv | P2 modelling |  | has | run in the app |  |
| BlendEdge | P2 modelling |  | has | run in the app | missing: curvature-continuous only where each blend ends on flat faces, else stays round; no variable radius |
| Boolean2Objects | P2 modelling |  | has | run in the app | missing: result chosen from a list, not cycled by clicking |
| BooleanDifference | P2 modelling |  | has | run in the app |  |
| BooleanIntersection | P2 modelling |  | has | run in the app |  |
| BooleanSplit | P2 modelling |  | has | run in the app |  |
| BooleanUnion | P2 modelling |  | has | run in the app |  |
| BoundingBox | P2 modelling |  | has | run in the app | missing: reports the size only; does not make the box |
| Box | P2 modelling |  | has | run in the app |  |
| Cage | P2 modelling |  | has | automated test |  |
| Catenary | P2 modelling |  | has | run in the app | missing: depth typed; gravity is the construction plane normal |
| Chamfer | P2 modelling |  | has | automated test |  |
| ChamferEdge | P2 modelling |  | has | run in the app | missing: all edges or named edges; no variable distance |
| Circle | P2 modelling |  | has | run in the app |  |
| CloseCrv | P2 modelling |  | has | run in the app |  |
| Cone | P2 modelling |  | has | run in the app | missing: no direction constraint |
| Conic | P2 modelling |  | has | run in the app |  |
| Copy | P2 modelling |  | has | run in the app | missing: one copy per run; no InPlace |
| CPlane | P2 modelling |  | has | run in the app |  |
| CreateSolid | P2 modelling |  | has | run in the app | missing: every enclosed space becomes a solid |
| Curve | P2 modelling |  | has | run in the app |  |
| CurveBoolean | P2 modelling |  | has | run in the app | missing: no AllRegions option |
| Cylinder | P2 modelling |  | has | run in the app |  |
| Dim | P2 modelling |  | has | run in the app |  |
| DimAligned | P2 modelling |  | has | run in the app |  |
| DimAngle | P2 modelling |  | has | run in the app |  |
| DimDiameter | P2 modelling |  | has | run in the app |  |
| DimRadius | P2 modelling |  | has | run in the app |  |
| Dir | P2 modelling |  | has | run in the app | missing: flips with an option; no direction arrows drawn yet |
| Distance | P2 modelling |  | has | run in the app |  |
| Divide | P2 modelling |  | has | run in the app |  |
| Ellipse | P2 modelling |  | has | run in the app | missing: no Diameter, foci, Vertical or around-curve options |
| Ellipsoid | P2 modelling |  | has | run in the app |  |
| Extend | P2 modelling |  | has | run in the app |  |
| Fillet | P2 modelling |  | has | automated test |  |
| FilletEdge | P2 modelling |  | has | run in the app | missing: all edges or named edges; no variable radius, rail type |
| FitCrv | P2 modelling |  | has | run in the app |  |
| Flow | P2 modelling |  | has | run in the app | missing: no RigidGroups, Line, Local, TargetSurface or PreserveStructure |
| Hatch | P2 modelling |  | has | run in the app |  |
| Helix | P2 modelling |  | has | run in the app | missing: no Vertical or AroundCurve options |
| Hyperbola | P2 modelling |  | has | run in the app |  |
| InterpCrv | P2 modelling |  | has | run in the app |  |
| Leader | P2 modelling |  | has | run in the app |  |
| Length | P2 modelling |  | has | run in the app |  |
| Line | P2 modelling |  | has | run in the app |  |
| Lines | P2 modelling |  | has | run in the app |  |
| Make2D | P2 modelling |  | has | run in the app | missing: no hidden lines, silhouettes or layout placement |
| MatchCrvDir | P2 modelling |  | has | run in the app |  |
| Mirror | P2 modelling |  | has | run in the app | missing: mirror line on the construction plane only |
| Move | P2 modelling |  | has | run in the app |  |
| MoveFace | P2 modelling |  | has | run in the app | missing: along the face normal only |
| Offset | P2 modelling |  | has | run in the app | missing: no Through point, corner styles, BothSides, Cap |
| OffsetCrvOnSrf | P2 modelling |  | has | run in the app | missing: one distance; no through-point |
| Orient | P2 modelling |  | has | run in the app |  |
| Orient3Pt | P2 modelling |  | has | run in the app |  |
| Parabola | P2 modelling |  | has | run in the app |  |
| Point | P2 modelling |  | has | run in the app |  |
| Points | P2 modelling |  | has | run in the app |  |
| Polygon | P2 modelling |  | has | run in the app | missing: no Star, edge length or circumscribed options |
| Polyline | P2 modelling |  | has | run in the app |  |
| Pyramid | P2 modelling |  | has | run in the app |  |
| Rectangle | P2 modelling |  | has | run in the app |  |
| Rotate | P2 modelling |  | has | run in the app |  |
| Rotate3D | P2 modelling |  | has | run in the app |  |
| Scale | P2 modelling |  | has | run in the app |  |
| Scale1D | P2 modelling |  | has | run in the app | missing: construction plane x only, not any direction |
| Scale2D | P2 modelling |  | has | run in the app |  |
| ScaleNU | P2 modelling |  | has | run in the app |  |
| Shell | P2 modelling |  | has | run in the app | missing: open faces typed by name, not clicked |
| Sphere | P2 modelling |  | has | run in the app |  |
| Spiral | P2 modelling |  | has | run in the app | missing: no AroundCurve option |
| Taper | P2 modelling |  | has | run in the app | missing: no Flat or Infinite options |
| Text | P2 modelling |  | has | run in the app |  |
| Torus | P2 modelling |  | has | run in the app |  |
| Twist | P2 modelling |  | has | run in the app | missing: no PreserveStructure; turns evenly, without easing in and out |
| Volume | P2 modelling |  | has | run in the app |  |
| 3DFace | P3 later | everyday work | has | not yet tried |  |
| 3View | P3 later | display and interface | has | run in the app |  |
| 4View | P3 later | display and interface | has | run in the app |  |
| About | P3 later | not applicable | not applicable |  | Rhino's own about box; Akriti has Help > About |
| AcadSchemes | P3 later | file and settings | has | run in the app |  |
| AddGuide | P3 later | everyday work | has | automated test |  |
| AddMissingBlockAttributeKeys | P3 later | file and settings | has | automated test |  |
| AddNextU | P3 later | everyday work | has | run in the app |  |
| AddNextV | P3 later | everyday work | has | run in the app |  |
| AddNgonsToMesh | P3 later | meshes | has | automated test |  |
| AddObjectsToBlock | P3 later | everyday work | has | not yet tried |  |
| AddPrevU | P3 later | everyday work | has | run in the app |  |
| AddPrevV | P3 later | everyday work | has | run in the app |  |
| AddToGroup | P3 later | everyday work | has | run in the app |  |
| Alerter | P3 later | not applicable | not applicable |  | Rhino's internal alert test command |
| AlignProfiles | P3 later | everyday work | has | automated test |  |
| AlignVertices | P3 later | SubD | has | automated test |  |
| ApplyBoxMapping | P3 later | rendering | has | tested in app by hand |  |
| ApplyCurves | P3 later | everyday work | has | run in the app | as ApplyCrv |
| ApplyCustomMapping | P3 later | rendering | has | automated test |  |
| ApplyCylindricalMapping | P3 later | rendering | has | tested in app by hand |  |
| ApplyMesh | P3 later | meshes | has | not yet tried |  |
| ApplyMeshUVN | P3 later | meshes | has | automated test |  |
| ApplyOcsMapping | P3 later | rendering | has | automated test |  |
| ApplyPlanarMapping | P3 later | rendering | has | automated test |  |
| ApplySphericalMapping | P3 later | rendering | has | automated test |  |
| ApplySurfaceMapping | P3 later | rendering | has | automated test |  |
| AreaCentroid | P3 later | everyday work | has | run in the app |  |
| AreaMoments | P3 later | everyday work | has | run in the app |  |
| ArrayCrvOnSrf | P3 later | everyday work | has | automated test |  |
| ArrayHole | P3 later | everyday work | has | run in the app |  |
| ArrayHolePolar | P3 later | everyday work | has | run in the app |  |
| Arrowhead | P3 later | everyday work | has | automated test |  |
| AssignBlankTexture | P3 later | rendering | has | automated test |  |
| AttachGHSData | P3 later | file and settings | lacks |  | notes for GHS, a ship stability program; of use only with its export |
| Audit | P3 later | file and settings | has | automated test |  |
| Audit3dmFile | P3 later | file and settings | has | not yet tried |  |
| AutoAlignCPlane | P3 later | everyday work | has | run in the app |  |
| AutomaticSubDFromMesh | P3 later | SubD | has | automated test |  |
| Autosave | P3 later | file and settings | has | run in the app |  |
| BackgroundBitmap | P3 later | display and interface | has | run in the app |  |
| Bake | P3 later | rendering | has | automated test |  |
| BakeMapping | P3 later | rendering | has | automated test |  |
| BatchRenderNamedViews | P3 later | rendering | has | run in the app |  |
| Bevel | P3 later | SubD | has | automated test |  |
| Blend | P3 later | everyday work | has | run in the app | as BlendCrv |
| Block | P3 later | everyday work | has | automated test |  |
| BlockEdit | P3 later | everyday work | has | automated test |  |
| BlockManager | P3 later | everyday work | has | run in the app |  |
| BlockResetScale | P3 later | everyday work | has | automated test |  |
| Boss | P3 later | everyday work | has | automated test |  |
| Bounce | P3 later | everyday work | has | automated test |  |
| BoxEdit | P3 later | everyday work | has | automated test |  |
| Bridge | P3 later | SubD | has | automated test |  |
| BringForward | P3 later | everyday work | has | automated test |  |
| BringToFront | P3 later | everyday work | has | automated test |  |
| BringViewportToTop | P3 later | display and interface | has | run in the app |  |
| CageEdit | P3 later | everyday work | has | automated test |  |
| Calc | P3 later | everyday work | has | automated test |  |
| CalcRPN | P3 later | everyday work | has | automated test |  |
| Camera | P3 later | display and interface | has | run in the app |  |
| Cancel | P3 later | display and interface | has | run in the app |  |
| Centermark | P3 later | everyday work | has | automated test |  |
| ChangeLayer | P3 later | everyday work | has | run in the app |  |
| ChangeSpace | P3 later | everyday work | has | automated test |  |
| ChangeToCurrentLayer | P3 later | everyday work | has | run in the app |  |
| Check | P3 later | file and settings | has | automated test |  |
| CheckInLicense | P3 later | not applicable | not applicable |  | returns a Rhino licence to McNeel's licence server |
| CheckNewObjects | P3 later | file and settings | has | run in the app |  |
| CheckOutLicense | P3 later | not applicable | not applicable |  | borrows a Rhino licence from McNeel's licence server |
| Clash | P3 later | everyday work | has | automated test |  |
| ClearAllMeshes | P3 later | meshes | has | run in the app |  |
| ClearAllObjectDisplayModes | P3 later | display and interface | has | automated test |  |
| ClearAnalysisMeshes | P3 later | meshes | has | run in the app |  |
| ClearClippingSections | P3 later | everyday work | has | automated test |  |
| ClearDrawOrder | P3 later | everyday work | has | not yet tried |  |
| ClearUndo | P3 later | file and settings | has | not yet tried |  |
| ClippingDrawings | P3 later | everyday work | has | automated test |  |
| ClippingPlane | P3 later | everyday work | has | tested in app by hand |  |
| ClippingPlaneProperties | P3 later | everyday work | has | run in the app |  |
| ClippingSections | P3 later | everyday work | has | run in the app |  |
| CloseRenderWindow | P3 later | rendering | has | run in the app |  |
| ClosestPt | P3 later | everyday work | has | run in the app |  |
| CloseViewport | P3 later | display and interface | has | run in the app |  |
| CollapseMeshEdge | P3 later | meshes | has | not yet tried |  |
| CollapseMeshFace | P3 later | meshes | has | not yet tried |  |
| CollapseMeshFacesByArea | P3 later | meshes | has | not yet tried |  |
| CollapseMeshFacesByAspectRatio | P3 later | meshes | has | not yet tried |  |
| CollapseMeshFacesByEdgeLength | P3 later | meshes | has | not yet tried |  |
| CollapseMeshVertex | P3 later | meshes | has | not yet tried |  |
| CommandHelp | P3 later | display and interface | has | run in the app |  |
| CommandHistory | P3 later | display and interface | has | run in the app |  |
| CommandList | P3 later | display and interface | has | run in the app |  |
| CommandPrompt | P3 later | display and interface | has | run in the app |  |
| Commands | P3 later | display and interface | has | run in the app |  |
| ComputeVertexColors | P3 later | meshes | has | automated test |  |
| Connect | P3 later | everyday work | has | automated test |  |
| Containers | P3 later | everyday work | has | run in the app |  |
| ContentFilter | P3 later | rendering | has | run in the app |  |
| ContinueCurve | P3 later | everyday work | has | not yet tried |  |
| ContinueInterpCrv | P3 later | everyday work | has | automated test |  |
| Convert | P3 later | everyday work | has | automated test |  |
| ConvertDots | P3 later | everyday work | has | automated test |  |
| ConvertExtrusion | P3 later | everyday work | has | not yet tried |  |
| ConvertTextToBlockAttribute | P3 later | everyday work | has | automated test |  |
| ConvertToBeziers | P3 later | everyday work | has | run in the app |  |
| ConvertToSingleSpans | P3 later | everyday work | has | not yet tried |  |
| CopyCPlaneSettingsToAll | P3 later | display and interface | has | run in the app |  |
| CopyCPlaneToAll | P3 later | display and interface | has | run in the app |  |
| CopyHole | P3 later | everyday work | has | run in the app |  |
| CopyLayout | P3 later | everyday work | has | automated test |  |
| CopyLinkedBlockDefinition | P3 later | everyday work | has | automated test |  |
| CopyRenderWindowToClipboard | P3 later | rendering | has | run in the app |  |
| CopyToClipboard | P3 later | everyday work | has | run in the app |  |
| CopyToLayer | P3 later | everyday work | has | run in the app |  |
| CopyViewportToDetail | P3 later | everyday work | has | run in the app |  |
| Crease | P3 later | SubD | has | automated test |  |
| CreaseSplitting | P3 later | SubD | has | not yet tried |  |
| CreateRegions | P3 later | everyday work | has | automated test |  |
| CreateUniqueBlock | P3 later | everyday work | has | not yet tried |  |
| Crv2View | P3 later | everyday work | has | not yet tried |  |
| CrvDeviation | P3 later | everyday work | has | run in the app | missing: reports numbers; no markers drawn |
| CrvEnd | P3 later | everyday work | has | not yet tried |  |
| CrvSeam | P3 later | everyday work | has | automated test |  |
| CrvStart | P3 later | everyday work | has | not yet tried |  |
| CSec | P3 later | everyday work | has | not yet tried |  |
| CullControlPolygon | P3 later | everyday work | has | run in the app |  |
| CullDegenerateMeshFaces | P3 later | meshes | has | not yet tried |  |
| Curvature | P3 later | everyday work | has | run in the app |  |
| CurvatureAnalysisOff | P3 later | display and interface | has | run in the app |  |
| CurvatureGraph | P3 later | everyday work | has | tested in app by hand |  |
| CurvatureGraphOff | P3 later | display and interface | has | run in the app |  |
| CurveThroughPolyline | P3 later | everyday work | has | run in the app |  |
| CurveThroughPt | P3 later | everyday work | has | run in the app |  |
| Cut | P3 later | everyday work | has | run in the app |  |
| CutPlane | P3 later | everyday work | has | not yet tried |  |
| CutVolume | P3 later | everyday work | has | automated test |  |
| DecimalPoint | P3 later | display and interface | has | run in the app |  |
| Delete | P3 later | everyday work | has | run in the app |  |
| DeleteFaces | P3 later | SubD | has | automated test |  |
| DeleteMeshNgons | P3 later | meshes | has | not yet tried |  |
| DeleteSubCrv | P3 later | everyday work | has | run in the app |  |
| Detail | P3 later | everyday work | has | not yet tried |  |
| Diameter | P3 later | everyday work | has | run in the app | missing: reports only; no dimension placed |
| DigBeep | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigCalibrate | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigCamera | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigClick | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigDisconnect | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| Digitize | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigLine | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigPause | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigScale | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigSection | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DigSketch | P3 later | hardware (digitizer arms) | lacks |  | needs a digitizer arm to build and try it with |
| DimArea | P3 later | everyday work | has | automated test |  |
| DimCreaseAngle | P3 later | everyday work | has | automated test |  |
| DimCurveLength | P3 later | everyday work | has | automated test |  |
| DimOrdinate | P3 later | everyday work | has | automated test |  |
| DimRecenterText | P3 later | everyday work | has | automated test |  |
| DimRotated | P3 later | everyday work | has | automated test |  |
| DimVolume | P3 later | everyday work | has | automated test |  |
| DirectionalLight | P3 later | rendering | has | automated test |  |
| DisableClippingPlane | P3 later | everyday work | has | run in the app |  |
| DisableOsnap | P3 later | display and interface | has | run in the app |  |
| DisplayCommandPrompt | P3 later | display and interface | has | run in the app |  |
| DisplayProperties | P3 later | display and interface | has | run in the app |  |
| Distribute | P3 later | everyday work | has | automated test |  |
| DivideAlongCreases | P3 later | SubD | has | not yet tried |  |
| DocumentProperties | P3 later | file and settings | has | run in the app |  |
| DocumentPropertiesPage | P3 later | file and settings | has | run in the app |  |
| DocumentText | P3 later | file and settings | has | run in the app |  |
| DollyZoom | P3 later | display and interface | has | run in the app |  |
| Domain | P3 later | everyday work | has | not yet tried |  |
| Dot | P3 later | everyday work | has | automated test |  |
| DownloadLibraryTextures | P3 later | rendering | has | run in the app |  |
| DraftAngleAnalysisOff | P3 later | display and interface | has | run in the app |  |
| DraftAnglePoint | P3 later | everyday work | has | not yet tried |  |
| DragCopy | P3 later | everyday work | has | run in the app |  |
| DragMode | P3 later | display and interface | has | run in the app |  |
| DragStrength | P3 later | display and interface | has | run in the app |  |
| DrapePt | P3 later | everyday work | has | automated test |  |
| DupAnnotationStyle | P3 later | everyday work | has | automated test |  |
| DupLayer | P3 later | everyday work | has | run in the app | missing: copies one layer, not its sub-layers |
| DupMeshEdge | P3 later | meshes | has | not yet tried |  |
| DupMeshHoleBoundary | P3 later | meshes | has | not yet tried |  |
| EarthAnchorPoint | P3 later | rendering | has | automated test |  |
| Echo | P3 later | file and settings | has | run in the app |  |
| EditClippingDrawings | P3 later | everyday work | has | not yet tried |  |
| EditLightByHighlight | P3 later | rendering | has | not yet tried |  |
| EditLightByLooking | P3 later | rendering | has | run in the app |  |
| EditPtOn | P3 later | everyday work | has | run in the app |  |
| EditPythonScript | P3 later | file and settings | has | run in the app |  |
| EditScript | P3 later | file and settings | has | run in the app |  |
| EMapOff | P3 later | display and interface | has | run in the app |  |
| EnableClippingPlane | P3 later | everyday work | has | run in the app |  |
| EndBulge | P3 later | everyday work | has | automated test |  |
| Enter | P3 later | display and interface | has | run in the app |  |
| EnterEnd | P3 later | display and interface | has | run in the app |  |
| Environments | P3 later | rendering | has | automated test |  |
| EvaluatePt | P3 later | everyday work | has | run in the app |  |
| Exit | P3 later | file and settings | has | run in the app |  |
| ExplodeBlock | P3 later | everyday work | has | automated test |  |
| Export | P3 later | file and settings | has | run in the app |  |
| ExportBitmaps | P3 later | file and settings | has | not yet tried |  |
| ExportClippingDrawings | P3 later | file and settings | has | not yet tried |  |
| ExportClippingSectionInfo | P3 later | file and settings | has | not yet tried |  |
| ExportLinkedBlocks | P3 later | file and settings | has | automated test |  |
| ExportRuiFile | P3 later | file and settings | has | run in the app |  |
| ExportWithOrigin | P3 later | file and settings | has | not yet tried |  |
| ExtendCrvOnSrf | P3 later | everyday work | has | automated test |  |
| ExtendDynamic | P3 later | everyday work | has | run in the app | as Extend |
| ExtractAnalysisMesh | P3 later | meshes | has | not yet tried |  |
| ExtractBadSrf | P3 later | file and settings | has | not yet tried |  |
| ExtractClippingSections | P3 later | everyday work | has | not yet tried |  |
| ExtractClippingSlices | P3 later | everyday work | has | automated test |  |
| ExtractConnectedMeshFaces | P3 later | meshes | has | not yet tried |  |
| ExtractControlPolygon | P3 later | everyday work | has | not yet tried |  |
| ExtractCurvatureGraph | P3 later | everyday work | has | not yet tried |  |
| ExtractCustomMappingObject | P3 later | rendering | has | automated test |  |
| ExtractDuplicateMeshFaces | P3 later | meshes | has | not yet tried |  |
| ExtractLineTypeSegments | P3 later | everyday work | has | not yet tried |  |
| ExtractMeshEdges | P3 later | meshes | has | not yet tried |  |
| ExtractMeshFaces | P3 later | meshes | has | tested in app by hand |  |
| ExtractMeshFacesByArea | P3 later | meshes | has | not yet tried |  |
| ExtractMeshFacesByAspectRatio | P3 later | meshes | has | not yet tried |  |
| ExtractMeshFacesByDraftAngle | P3 later | meshes | has | not yet tried |  |
| ExtractMeshFacesByEdgeLength | P3 later | meshes | has | not yet tried |  |
| ExtractMeshPart | P3 later | meshes | has | not yet tried |  |
| ExtractNonManifoldMeshEdges | P3 later | meshes | has | not yet tried |  |
| ExtractOriginalCaptives | P3 later | everyday work | has | automated test |  |
| ExtractPipedCurve | P3 later | everyday work | has | automated test |  |
| ExtractPt | P3 later | everyday work | has | run in the app |  |
| ExtractRenderMesh | P3 later | meshes | has | not yet tried |  |
| ExtractSubCrv | P3 later | everyday work | has | run in the app |  |
| ExtractUVMesh | P3 later | meshes | has | not yet tried |  |
| ExtractWireframe | P3 later | display and interface | has | automated test |  |
| ExtrudeMesh | P3 later | meshes | has | not yet tried |  |
| ExtrudeSubD | P3 later | SubD | has | automated test |  |
| Fair | P3 later | everyday work | has | run in the app | missing: relaxes control points; no curvature graph shown |
| FileExplorer | P3 later | file and settings | has | run in the app |  |
| Fill | P3 later | SubD | has | automated test |  |
| FilletCorners | P3 later | everyday work | has | automated test |  |
| FillMeshHole | P3 later | meshes | has | not yet tried |  |
| FillMeshHoles | P3 later | meshes | has | automated test |  |
| FindText | P3 later | everyday work | has | automated test |  |
| FixedLengthCrvEdit | P3 later | everyday work | has | automated test |  |
| FlatShade | P3 later | display and interface | has | run in the app |  |
| FoldFace | P3 later | SubD | has | automated test |  |
| Fullscreen | P3 later | display and interface | has | run in the app |  |
| GCon | P3 later | everyday work | has | automated test |  |
| GetDocumentUserText | P3 later | file and settings | has | automated test |  |
| GetIssueState | P3 later | not applicable | not applicable |  | looks up a bug in McNeel's own issue tracker |
| GetUserText | P3 later | everyday work | has | automated test |  |
| GradientView | P3 later | display and interface | has | run in the app |  |
| Grasshopper | P3 later | file and settings | has | run in the app |  |
| GrasshopperDeveloperSettings | P3 later | not applicable | not applicable |  | Grasshopper plug-in development settings for Rhino's Grasshopper |
| GrasshopperFolders | P3 later | not applicable | not applicable |  | folders where Rhino's Grasshopper looks for its plug-ins |
| GrasshopperGetSDKDocumentation | P3 later | not applicable | not applicable |  | downloads McNeel's Grasshopper SDK help |
| GrasshopperIgnorePlugin | P3 later | not applicable | not applicable |  | skips a Grasshopper plug-in assembly when Rhino's Grasshopper starts |
| GrasshopperLoadOneByOne | P3 later | not applicable | not applicable |  | asks about each Grasshopper plug-in assembly as Rhino's Grasshopper starts |
| GrasshopperPlayer | P3 later | file and settings | has | not yet tried |  |
| GrasshopperPluginList | P3 later | not applicable | not applicable |  | lists Grasshopper plug-in assemblies loaded into Rhino |
| Grid | P3 later | display and interface | has | run in the app |  |
| GroundPlane | P3 later | rendering | has | automated test |  |
| Group | P3 later | everyday work | has | tested in app by hand |  |
| Gumball | P3 later | display and interface | has | run in the app |  |
| GumballAlignment | P3 later | display and interface | has | run in the app |  |
| GumballAutoReset | P3 later | display and interface | has | run in the app |  |
| GumballDynamicRelocate | P3 later | display and interface | has | run in the app |  |
| GumballRelocate | P3 later | display and interface | has | run in the app |  |
| GumballReset | P3 later | display and interface | has | run in the app |  |
| GumballScaleMode | P3 later | display and interface | has | run in the app |  |
| GumballSettings | P3 later | display and interface | has | run in the app |  |
| HandleCurve | P3 later | everyday work | has | not yet tried |  |
| HatchBase | P3 later | everyday work | has | not yet tried |  |
| HatchScale | P3 later | everyday work | has | automated test |  |
| HBar | P3 later | everyday work | has | automated test |  |
| Help | P3 later | display and interface | has | run in the app |  |
| Hide | P3 later | display and interface | has | tested in app by hand |  |
| HideInDetail | P3 later | display and interface | has | automated test |  |
| HideLayersInDetail | P3 later | display and interface | has | not yet tried |  |
| HidePt | P3 later | display and interface | has | run in the app |  |
| HideRenderMesh | P3 later | meshes | has | run in the app |  |
| HideSwap | P3 later | display and interface | has | run in the app |  |
| HighlightObjectLayers | P3 later | display and interface | has | run in the app |  |
| History | P3 later | everyday work | has | tested in app by hand |  |
| HistoryPurge | P3 later | everyday work | has | run in the app |  |
| HistoryUpdate | P3 later | everyday work | has | run in the app |  |
| Hydrostatics | P3 later | everyday work | has | automated test |  |
| Hyperlink | P3 later | file and settings | has | not yet tried |  |
| IgesImportOptions | P3 later | file and settings | has | not yet tried |  |
| IGESStudy | P3 later | file and settings | has | automated test |  |
| Import | P3 later | file and settings | has | run in the app |  |
| ImportAnnotationStyles | P3 later | file and settings | has | not yet tried |  |
| ImportLayout | P3 later | file and settings | has | run in the app |  |
| IncrementalSave | P3 later | file and settings | has | run in the app |  |
| InfinitePlane | P3 later | everyday work | has | automated test |  |
| Insert | P3 later | file and settings | has | automated test |  |
| InsertControlPoint | P3 later | everyday work | has | automated test |  |
| InsertEdge | P3 later | SubD | has | automated test |  |
| InsertEditPoint | P3 later | everyday work | has | not yet tried |  |
| InsertKink | P3 later | everyday work | has | automated test |  |
| InsertLineIntoCrv | P3 later | everyday work | has | automated test |  |
| InsertPoint | P3 later | SubD | has | automated test |  |
| Inset | P3 later | SubD | has | automated test |  |
| IntersectSelf | P3 later | everyday work | has | automated test |  |
| Invert | P3 later | everyday work | has | run in the app |  |
| InvertPt | P3 later | everyday work | has | run in the app |  |
| Isolate | P3 later | display and interface | has | run in the app |  |
| IsolateLock | P3 later | display and interface | has | run in the app |  |
| Isometric | P3 later | display and interface | has | run in the app |  |
| JoinCopy | P3 later | everyday work | has | not yet tried |  |
| Lasso | P3 later | display and interface | has | run in the app |  |
| Layer | P3 later | everyday work | has | run in the app |  |
| LayerBook | P3 later | everyday work | has | not yet tried |  |
| LayerStateManager | P3 later | everyday work | has | run in the app |  |
| Layout | P3 later | everyday work | has | run in the app |  |
| LayoutProperties | P3 later | everyday work | has | run in the app |  |
| Layouts | P3 later | everyday work | has | run in the app |  |
| Libraries | P3 later | rendering | has | tested in app by hand |  |
| Lights | P3 later | rendering | has | run in the app |  |
| LimitReferenceModel | P3 later | file and settings | has | automated test |  |
| LinearLight | P3 later | rendering | has | automated test |  |
| LineThroughPt | P3 later | everyday work | has | run in the app |  |
| LinetypeDisplay | P3 later | display and interface | has | run in the app |  |
| Linetypes | P3 later | everyday work | has | run in the app |  |
| List | P3 later | everyday work | has | automated test |  |
| LoadScript | P3 later | file and settings | has | run in the app |  |
| Lock | P3 later | display and interface | has | tested in app by hand |  |
| LockSwap | P3 later | display and interface | has | run in the app |  |
| LockViewport | P3 later | display and interface | has | run in the app |  |
| Login | P3 later | not applicable | not applicable |  | signs in to a McNeel (Rhino) account |
| Logout | P3 later | not applicable | not applicable |  | signs out of a McNeel (Rhino) account |
| MacroEditor | P3 later | file and settings | has | run in the app |  |
| Macros | P3 later | file and settings | has | run in the app |  |
| Maelstrom | P3 later | everyday work | has | automated test |  |
| MakeHole | P3 later | everyday work | has | run in the app |  |
| MakeSubDFriendly | P3 later | SubD | has | automated test |  |
| MakeUniform | P3 later | everyday work | has | run in the app | missing: drops weights on rational curves |
| MakeUniformUV | P3 later | everyday work | has | not yet tried |  |
| MappingWidget | P3 later | rendering | has | tested in app by hand |  |
| MappingWidgetOff | P3 later | rendering | has | tested in app by hand |  |
| MarkFoci | P3 later | everyday work | has | not yet tried |  |
| Match | P3 later | everyday work | has | run in the app |  |
| MatchAnnotation | P3 later | everyday work | has | automated test |  |
| MatchLayer | P3 later | everyday work | has | run in the app |  |
| MatchMapping | P3 later | rendering | has | automated test |  |
| MatchMeshEdge | P3 later | meshes | has | not yet tried |  |
| MatchProperties | P3 later | everyday work | has | run in the app | missing: layer, colour, line style, optionally name and user text; not material yet |
| Materials | P3 later | rendering | has | run in the app |  |
| Maximize | P3 later | display and interface | has | run in the app |  |
| MaxViewport | P3 later | display and interface | has | run in the app |  |
| Menus | P3 later | display and interface | has | run in the app |  |
| Merge2MeshFaces | P3 later | meshes | has | not yet tried |  |
| MergeAllCoplanarFaces | P3 later | everyday work | has | automated test |  |
| MergeCoplanarFace | P3 later | everyday work | has | not yet tried |  |
| MergeCrv | P3 later | everyday work | has | not yet tried |  |
| MergeFaces | P3 later | everyday work | has | automated test |  |
| Mesh | P3 later | meshes | has | tested in app by hand |  |
| MeshBooleanDifference | P3 later | meshes | has | not yet tried |  |
| MeshBooleanIntersection | P3 later | meshes | has | not yet tried |  |
| MeshBooleanSplit | P3 later | meshes | has | not yet tried |  |
| MeshBooleanUnion | P3 later | meshes | has | not yet tried |  |
| MeshBox | P3 later | meshes | has | tested in app by hand |  |
| MeshCone | P3 later | meshes | has | automated test |  |
| MeshCylinder | P3 later | meshes | has | automated test |  |
| MeshEllipsoid | P3 later | meshes | has | automated test |  |
| MeshFromLines | P3 later | meshes | has | not yet tried |  |
| MeshFromPoints | P3 later | meshes | has | not yet tried |  |
| MeshIntersect | P3 later | meshes | has | not yet tried |  |
| MeshOutline | P3 later | meshes | has | automated test |  |
| MeshPatch | P3 later | meshes | has | not yet tried |  |
| MeshPlane | P3 later | meshes | has | automated test |  |
| MeshPolyline | P3 later | meshes | has | not yet tried |  |
| MeshRepair | P3 later | meshes | has | automated test |  |
| MeshSelfIntersect | P3 later | meshes | has | not yet tried |  |
| MeshSphere | P3 later | meshes | has | tested in app by hand |  |
| MeshSplit | P3 later | meshes | has | automated test |  |
| MeshToNURB | P3 later | meshes | has | automated test |  |
| MeshTorus | P3 later | meshes | has | automated test |  |
| MeshTrim | P3 later | meshes | has | not yet tried |  |
| MeshTruncatedCone | P3 later | meshes | has | automated test |  |
| MigratePlugins | P3 later | not applicable | not applicable |  | moves Rhino plug-ins between Rhino versions |
| Minimize | P3 later | display and interface | has | run in the app |  |
| MirrorHole | P3 later | everyday work | has | run in the app |  |
| ModelBasepoint | P3 later | file and settings | has | automated test |  |
| ModifyRadius | P3 later | everyday work | has | automated test |  |
| MoveCrv | P3 later | everyday work | has | automated test |  |
| MoveEdge | P3 later | everyday work | has | automated test |  |
| MoveExtractedIsocurve | P3 later | everyday work | has | automated test |  |
| MoveHole | P3 later | everyday work | has | tested in app by hand |  |
| MoveTargetToObjects | P3 later | display and interface | has | run in the app |  |
| MoveUntrimmedEdge | P3 later | everyday work | has | automated test |  |
| MoveUntrimmedFace | P3 later | everyday work | has | automated test |  |
| MoveUVN | P3 later | everyday work | has | automated test |  |
| MPlane | P3 later | everyday work | has | run in the app |  |
| MultiPause | P3 later | display and interface | has | run in the app |  |
| MultiPipe | P3 later | SubD | has | automated test |  |
| NamedCPlane | P3 later | everyday work | has | run in the app |  |
| NamedPosition | P3 later | display and interface | has | automated test |  |
| NamedSelections | P3 later | display and interface | has | run in the app |  |
| NamedView | P3 later | display and interface | has | run in the app |  |
| NestedClippingDrawing | P3 later | everyday work | lacks |  | the public pages read so far do not say what it does |
| New | P3 later | file and settings | has | run in the app |  |
| NewFloatingViewport | P3 later | display and interface | has | run in the app |  |
| NewViewport | P3 later | display and interface | has | run in the app |  |
| NextOrthoViewport | P3 later | display and interface | has | run in the app |  |
| NextPerspectiveViewport | P3 later | display and interface | has | run in the app |  |
| NextU | P3 later | everyday work | has | run in the app |  |
| NextV | P3 later | everyday work | has | run in the app |  |
| NextViewport | P3 later | display and interface | has | run in the app |  |
| NextViewportToTop | P3 later | display and interface | has | run in the app |  |
| NoEcho | P3 later | file and settings | has | run in the app |  |
| NonmanifoldMerge | P3 later | meshes | has | automated test |  |
| Notes | P3 later | file and settings | has | run in the app |  |
| Notifications | P3 later | not applicable | not applicable |  | shows messages from McNeel's account service |
| OffsetMesh | P3 later | meshes | has | automated test |  |
| OffsetMultiple | P3 later | everyday work | has | run in the app |  |
| OffsetNormal | P3 later | everyday work | has | not yet tried |  |
| OffsetSubD | P3 later | SubD | has | automated test |  |
| OneLayerOff | P3 later | everyday work | has | run in the app |  |
| OneLayerOn | P3 later | everyday work | has | run in the app |  |
| OneView | P3 later | display and interface | has | run in the app |  |
| Open | P3 later | file and settings | has | run in the app |  |
| OpenURL | P3 later | file and settings | has | run in the app |  |
| Options | P3 later | file and settings | has | run in the app |  |
| OptionsExport | P3 later | file and settings | has | run in the app |  |
| OptionsImport | P3 later | file and settings | has | run in the app |  |
| OptionsPage | P3 later | file and settings | has | run in the app |  |
| OrientCameraToSrf | P3 later | everyday work | has | run in the app |  |
| OrientCrvToEdge | P3 later | everyday work | has | automated test |  |
| OrientOnCrv | P3 later | everyday work | has | automated test |  |
| Ortho | P3 later | display and interface | has | run in the app |  |
| OrthoAngle | P3 later | display and interface | has | run in the app |  |
| OrthoSnapToCPlaneZ | P3 later | display and interface | has | run in the app |  |
| Osnap | P3 later | display and interface | has | run in the app |  |
| PackageManager | P3 later | not applicable | not applicable |  | McNeel's online plug-in store for Rhino |
| PackSubDFaces | P3 later | SubD | has | automated test | as PackTextures |
| PackTextures | P3 later | rendering | has | automated test |  |
| Pan | P3 later | display and interface | has | run in the app |  |
| Parabola3Pt | P3 later | everyday work | has | automated test |  |
| Paraboloid | P3 later | everyday work | has | run in the app | missing: by focal length and depth only |
| Paste | P3 later | everyday work | has | run in the app |  |
| PatchSingleFace | P3 later | everyday work | has | automated test |  |
| Pause | P3 later | display and interface | has | run in the app |  |
| PerspectiveAngle | P3 later | display and interface | has | run in the app |  |
| PerspectiveMatch | P3 later | display and interface | has | not yet tried |  |
| Picture | P3 later | display and interface | has | automated test |  |
| PlaceHole | P3 later | everyday work | has | run in the app |  |
| Plan | P3 later | display and interface | has | run in the app |  |
| Planar | P3 later | everyday work | has | run in the app |  |
| PlanarDifference | P3 later | everyday work | has | run in the app |  |
| PlanarIntersection | P3 later | everyday work | has | run in the app |  |
| PlanarMesh | P3 later | meshes | has | automated test |  |
| PlanarUnion | P3 later | everyday work | has | run in the app |  |
| PlaneThroughPt | P3 later | everyday work | has | run in the app |  |
| PlayAnimation | P3 later | rendering | has | run in the app |  |
| PlugInManager | P3 later | not applicable | not applicable |  | loads and unloads Rhino plug-ins (.rhp files), which only run inside Rhino |
| PointCloud | P3 later | meshes | has | not yet tried |  |
| PointCloudContour | P3 later | meshes | has | not yet tried |  |
| PointCloudSection | P3 later | meshes | has | not yet tried |  |
| PointDeviation | P3 later | everyday work | has | automated test |  |
| PointGrid | P3 later | everyday work | has | run in the app |  |
| PointLight | P3 later | rendering | has | automated test |  |
| PointsFromUV | P3 later | everyday work | has | not yet tried |  |
| PointsOff | P3 later | display and interface | has | run in the app |  |
| PointsOn | P3 later | everyday work | has | tested in app by hand |  |
| PolygonCount | P3 later | meshes | has | not yet tried |  |
| PolylineOnMesh | P3 later | meshes | has | not yet tried |  |
| PopupMenu | P3 later | display and interface | has | run in the app |  |
| PopupPopular | P3 later | display and interface | has | run in the app |  |
| PopupToolbar | P3 later | display and interface | has | run in the app |  |
| PrevU | P3 later | everyday work | has | run in the app |  |
| PrevV | P3 later | everyday work | has | run in the app |  |
| PrevViewport | P3 later | display and interface | has | run in the app |  |
| Print | P3 later | file and settings | has | run in the app |  |
| PrintDisplay | P3 later | file and settings | has | run in the app |  |
| ProjectOsnap | P3 later | display and interface | has | run in the app |  |
| Properties | P3 later | everyday work | has | run in the app |  |
| PropertiesPage | P3 later | everyday work | has | run in the app |  |
| PtOffSelected | P3 later | everyday work | has | run in the app |  |
| Purge | P3 later | file and settings | has | automated test |  |
| PurgeRefObjects | P3 later | file and settings | has | not yet tried |  |
| PushPull | P3 later | everyday work | has | automated test |  |
| PushViewportToBack | P3 later | display and interface | has | run in the app |  |
| QuadrangulateMesh | P3 later | meshes | has | not yet tried |  |
| QuadRemesh | P3 later | meshes | has | automated test |  |
| Radiate | P3 later | everyday work | has | automated test |  |
| RadiateFind | P3 later | everyday work | has | not yet tried |  |
| Radius | P3 later | everyday work | has | run in the app | missing: reports only; no dimension placed |
| ReadCommandFile | P3 later | file and settings | has | run in the app |  |
| ReadEveryIGESEntity | P3 later | file and settings | has | not yet tried |  |
| ReadViewportsFromFile | P3 later | file and settings | has | not yet tried |  |
| RebuildCrvNonUniform | P3 later | everyday work | has | run in the app |  |
| RebuildMesh | P3 later | meshes | has | not yet tried |  |
| RebuildMeshNormals | P3 later | meshes | has | not yet tried |  |
| RecordAnimation | P3 later | rendering | has | run in the app |  |
| RectangularLight | P3 later | rendering | has | automated test |  |
| Redo | P3 later | everyday work | has | run in the app |  |
| RedoMultiple | P3 later | everyday work | has | automated test |  |
| RedoView | P3 later | display and interface | has | run in the app |  |
| ReduceMesh | P3 later | meshes | has | not yet tried |  |
| ReducePointCloud | P3 later | meshes | has | not yet tried |  |
| ReducePolyline | P3 later | everyday work | has | run in the app |  |
| Reflect | P3 later | SubD | has | automated test |  |
| RefreshAllTextures | P3 later | rendering | has | automated test |  |
| RefreshShade | P3 later | display and interface | has | run in the app |  |
| ReleaseFromCage | P3 later | everyday work | has | automated test |  |
| RemapCPlane | P3 later | everyday work | has | automated test |  |
| RememberCopyOptions | P3 later | everyday work | has | not yet tried |  |
| RemoveAllNakedMicroEdges | P3 later | everyday work | has | not yet tried |  |
| RemoveControlPoint | P3 later | everyday work | has | automated test |  |
| RemoveCrease | P3 later | SubD | has | automated test |  |
| RemoveFromGroup | P3 later | everyday work | has | run in the app |  |
| RemoveGuide | P3 later | everyday work | has | automated test |  |
| RemoveMappingChannel | P3 later | rendering | has | automated test |  |
| RemoveMultiKnot | P3 later | everyday work | has | automated test |  |
| RemovePerFaceColors | P3 later | meshes | has | not yet tried |  |
| RemoveSymmetry | P3 later | SubD | has | automated test |  |
| Render | P3 later | rendering | has | run in the app |  |
| RenderArctic | P3 later | rendering | has | run in the app |  |
| RenderAssignMaterialToLayer | P3 later | rendering | has | tested in app by hand |  |
| RenderAssignMaterialToLayersOfObjects | P3 later | rendering | has | automated test |  |
| RenderAssignMaterialToObjects | P3 later | rendering | has | tested in app by hand |  |
| RenderBlowup | P3 later | rendering | has | run in the app |  |
| Rendering | P3 later | rendering | has | run in the app |  |
| RenderInWindow | P3 later | rendering | has | run in the app |  |
| RenderMergeIdenticalMaterials | P3 later | rendering | has | automated test |  |
| RenderOpenLastRendering | P3 later | rendering | has | run in the app |  |
| RenderOpenRenderImage | P3 later | rendering | has | run in the app |  |
| RenderPreview | P3 later | rendering | has | run in the app |  |
| RenderPreviewInWindow | P3 later | rendering | has | run in the app |  |
| RenderPreviewWindow | P3 later | rendering | has | run in the app |  |
| RenderReportImageFiles | P3 later | rendering | has | automated test |  |
| RenderReportMissingImageFiles | P3 later | rendering | has | automated test |  |
| RenderWindow | P3 later | rendering | has | run in the app |  |
| RepairSubD | P3 later | SubD | has | automated test |  |
| Repeat | P3 later | display and interface | has | run in the app |  |
| ReplaceBlock | P3 later | everyday work | has | not yet tried |  |
| Rescue3dmFile | P3 later | file and settings | has | not yet tried |  |
| RescueBlockOrphans | P3 later | file and settings | has | automated test |  |
| Reset | P3 later | display and interface | has | run in the app |  |
| ResetMessageBoxes | P3 later | not applicable | not applicable |  | resets Rhino's "don't show again" boxes |
| Restore | P3 later | display and interface | has | run in the app |  |
| RevCloud | P3 later | everyday work | has | automated test |  |
| Revert | P3 later | file and settings | has | run in the app |  |
| RevolvedHole | P3 later | everyday work | has | run in the app |  |
| Rib | P3 later | everyday work | has | automated test |  |
| RibbonOffset | P3 later | everyday work | has | not yet tried |  |
| RLeaderEdit | P3 later | everyday work | has | automated test | as SetText |
| RotateCamera | P3 later | display and interface | has | run in the app |  |
| RotateHole | P3 later | everyday work | has | run in the app |  |
| RotateView | P3 later | display and interface | has | run in the app |  |
| RoundHole | P3 later | everyday work | has | tested in app by hand |  |
| RTextEdit | P3 later | everyday work | has | automated test | as SetText |
| Run | P3 later | file and settings | has | run in the app |  |
| RunPythonScript | P3 later | file and settings | has | run in the app |  |
| RunScript | P3 later | file and settings | has | run in the app |  |
| Save | P3 later | file and settings | has | run in the app |  |
| SaveACopy | P3 later | file and settings | has | run in the app |  |
| SaveAs | P3 later | file and settings | has | run in the app |  |
| SaveAsTemplate | P3 later | file and settings | has | run in the app |  |
| SaveClippingSectionCPlanes | P3 later | file and settings | has | run in the app |  |
| SaveClippingSectionViews | P3 later | file and settings | has | run in the app |  |
| SaveRenderWindowAs | P3 later | rendering | has | run in the app |  |
| SaveSmall | P3 later | file and settings | has | run in the app |  |
| SaveWindowLayout | P3 later | file and settings | has | run in the app |  |
| ScaleByPlane | P3 later | everyday work | has | automated test |  |
| ScalePositions | P3 later | everyday work | has | automated test |  |
| ScaleTextHeight | P3 later | everyday work | has | automated test |  |
| ScreenCaptureToClipboard | P3 later | display and interface | has | run in the app |  |
| ScreenCaptureToFile | P3 later | display and interface | has | run in the app |  |
| ScriptEditor | P3 later | file and settings | has | run in the app |  |
| SelAll | P3 later | everyday work | has | run in the app |  |
| SelAnnotationStyle | P3 later | everyday work | has | automated test |  |
| SelBadObjects | P3 later | file and settings | has | automated test |  |
| SelBlockInstance | P3 later | everyday work | has | not yet tried |  |
| SelBlockInstanceNamed | P3 later | everyday work | has | not yet tried |  |
| SelBoundary | P3 later | everyday work | has | run in the app | missing: boundary must be a flat closed curve |
| SelBox | P3 later | everyday work | has | run in the app | missing: whole object inside an axis-aligned box |
| SelBrush | P3 later | everyday work | has | run in the app |  |
| SelBrushPoints | P3 later | everyday work | has | run in the app |  |
| SelCaptives | P3 later | everyday work | has | automated test |  |
| SelChain | P3 later | everyday work | has | run in the app |  |
| SelChildren | P3 later | everyday work | has | run in the app |  |
| SelCircular | P3 later | everyday work | has | run in the app |  |
| SelClippingPlane | P3 later | everyday work | has | not yet tried |  |
| SelClippingPlaneInViewport | P3 later | everyday work | has | not yet tried |  |
| SelClosedCrv | P3 later | everyday work | has | run in the app |  |
| SelClosedMesh | P3 later | meshes | has | not yet tried |  |
| SelClosedPolysrf | P3 later | everyday work | has | run in the app |  |
| SelClosedSrf | P3 later | everyday work | has | run in the app |  |
| SelClosedSubD | P3 later | SubD | has | not yet tried |  |
| SelColor | P3 later | everyday work | has | run in the app |  |
| SelConnected | P3 later | everyday work | has | run in the app |  |
| SelConnectedMeshFaces | P3 later | meshes | has | not yet tried |  |
| SelControlPoint | P3 later | everyday work | has | run in the app |  |
| SelControlPointRegion | P3 later | everyday work | has | run in the app |  |
| SelControls | P3 later | everyday work | has | automated test |  |
| SelCrossing | P3 later | everyday work | has | run in the app |  |
| SelCrv | P3 later | everyday work | has | run in the app |  |
| SelDetail | P3 later | everyday work | has | not yet tried |  |
| SelDim | P3 later | everyday work | has | run in the app |  |
| SelDimAngular | P3 later | everyday work | has | run in the app |  |
| SelDimCentermark | P3 later | everyday work | has | automated test |  |
| SelDimLinear | P3 later | everyday work | has | run in the app |  |
| SelDimOrdinate | P3 later | everyday work | has | automated test |  |
| SelDimOverride | P3 later | everyday work | has | automated test |  |
| SelDimRadial | P3 later | everyday work | has | run in the app |  |
| SelDimTextOverride | P3 later | everyday work | has | automated test |  |
| SelDot | P3 later | everyday work | has | automated test |  |
| SelDup | P3 later | everyday work | has | run in the app | missing: matches by size, box and measures |
| SelDupAll | P3 later | everyday work | has | run in the app |  |
| Select | P3 later | everyday work | has | automated test |  |
| SelectionFilter | P3 later | display and interface | has | run in the app |  |
| SelectionFilterEdges | P3 later | display and interface | has | run in the app |  |
| SelectionFilterEnable | P3 later | display and interface | has | run in the app |  |
| SelectionFilterFaces | P3 later | display and interface | has | run in the app |  |
| SelectionFilterNone | P3 later | display and interface | has | run in the app |  |
| SelectionFilterToggle | P3 later | display and interface | has | run in the app |  |
| SelectionFilterVertices | P3 later | display and interface | has | run in the app |  |
| SelEdgeLoop | P3 later | SubD | has | automated test |  |
| SelEdgeRing | P3 later | SubD | has | automated test |  |
| SelExtrusion | P3 later | everyday work | has | automated test |  |
| SelFaceLoop | P3 later | SubD | has | automated test |  |
| SelFacesToBoundary | P3 later | SubD | has | not yet tried |  |
| SelFence | P3 later | everyday work | has | run in the app |  |
| SelFontUse | P3 later | everyday work | has | not yet tried |  |
| SelGroup | P3 later | everyday work | has | run in the app |  |
| SelHatch | P3 later | everyday work | has | run in the app |  |
| SelID | P3 later | everyday work | has | run in the app |  |
| SelKey | P3 later | everyday work | has | run in the app |  |
| SelKeyValue | P3 later | everyday work | has | run in the app |  |
| SelLast | P3 later | everyday work | has | run in the app |  |
| SelLayer | P3 later | everyday work | has | run in the app |  |
| SelLayerNumber | P3 later | everyday work | has | not yet tried |  |
| SelLeader | P3 later | everyday work | has | run in the app |  |
| SelLight | P3 later | rendering | has | automated test |  |
| SelLine | P3 later | everyday work | has | run in the app |  |
| SelLinetype | P3 later | everyday work | has | automated test |  |
| SelMappingWidget | P3 later | rendering | has | run in the app |  |
| SelMaterialName | P3 later | rendering | has | automated test |  |
| SelMesh | P3 later | meshes | has | not yet tried |  |
| SelMeshEdges | P3 later | meshes | has | automated test |  |
| SelMeshFacesByArea | P3 later | meshes | has | not yet tried |  |
| SelMeshFacesByAspectRatio | P3 later | meshes | has | not yet tried |  |
| SelMeshFacesByDraftAngle | P3 later | meshes | has | not yet tried |  |
| SelMeshFacesByEdgeLength | P3 later | meshes | has | not yet tried |  |
| SelMeshPart | P3 later | meshes | has | not yet tried |  |
| SelMirroredBlocks | P3 later | everyday work | has | automated test |  |
| SelNakedMeshEdgePt | P3 later | meshes | has | not yet tried |  |
| SelName | P3 later | everyday work | has | run in the app |  |
| SelNamedViewWidget | P3 later | everyday work | has | run in the app |  |
| SelNone | P3 later | everyday work | has | run in the app |  |
| SelNonManifold | P3 later | meshes | has | not yet tried |  |
| SelObjectsWithHistory | P3 later | everyday work | has | not yet tried |  |
| SelOpenCrv | P3 later | everyday work | has | run in the app |  |
| SelOpenMesh | P3 later | meshes | has | not yet tried |  |
| SelOpenPolysrf | P3 later | everyday work | has | run in the app |  |
| SelOpenSrf | P3 later | everyday work | has | run in the app |  |
| SelOpenSubD | P3 later | SubD | has | automated test |  |
| SelParents | P3 later | everyday work | has | run in the app |  |
| SelPicture | P3 later | everyday work | has | automated test |  |
| SelPlanarCrv | P3 later | everyday work | has | run in the app |  |
| SelPlanarSrf | P3 later | everyday work | has | run in the app |  |
| SelPolyline | P3 later | everyday work | has | run in the app |  |
| SelPolysrf | P3 later | everyday work | has | run in the app |  |
| SelPrev | P3 later | everyday work | has | run in the app |  |
| SelPt | P3 later | everyday work | has | run in the app |  |
| SelPtCloud | P3 later | meshes | has | not yet tried |  |
| SelRectangular | P3 later | everyday work | has | run in the app |  |
| SelRenderColor | P3 later | rendering | has | automated test |  |
| SelSelfIntersectingCrv | P3 later | everyday work | has | automated test |  |
| SelShortCrv | P3 later | everyday work | has | run in the app |  |
| SelSmall | P3 later | everyday work | has | run in the app |  |
| SelSrf | P3 later | everyday work | has | run in the app |  |
| SelSubD | P3 later | SubD | has | automated test |  |
| SelSubDEdges | P3 later | SubD | has | not yet tried |  |
| SelSubDFriendlyCrv | P3 later | SubD | has | automated test |  |
| SelText | P3 later | everyday work | has | run in the app |  |
| SelTrimmedSrf | P3 later | everyday work | has | run in the app |  |
| SelU | P3 later | everyday work | has | run in the app |  |
| SelUntrimmedSrf | P3 later | everyday work | has | run in the app |  |
| SelUV | P3 later | everyday work | has | run in the app |  |
| SelV | P3 later | everyday work | has | run in the app |  |
| SelValue | P3 later | everyday work | has | automated test |  |
| SelVisible | P3 later | everyday work | has | run in the app |  |
| SelVolumeObject | P3 later | everyday work | has | run in the app |  |
| SelVolumePipe | P3 later | everyday work | has | automated test |  |
| SelVolumeSphere | P3 later | everyday work | has | run in the app |  |
| SelWindow | P3 later | everyday work | has | run in the app |  |
| SendBackward | P3 later | everyday work | has | not yet tried |  |
| SendToBack | P3 later | everyday work | has | automated test |  |
| SetActiveViewport | P3 later | display and interface | has | run in the app |  |
| SetCurrentAnnotationStyle | P3 later | everyday work | has | automated test |  |
| SetCurrentRenderPlugIn | P3 later | not applicable | not applicable |  | chooses which Rhino render plug-in renders; Akriti has one renderer |
| SetCustomLinetype | P3 later | everyday work | has | not yet tried |  |
| SetDimensionLayer | P3 later | everyday work | has | automated test |  |
| SetDisplayMode | P3 later | display and interface | has | tested in app by hand |  |
| SetDocumentUserText | P3 later | file and settings | has | automated test |  |
| SetFlythroughAnimation | P3 later | rendering | has | automated test |  |
| SetGroupName | P3 later | everyday work | has | run in the app |  |
| SetIgesLayerLevelMap | P3 later | file and settings | has | automated test |  |
| SetLayerLinetype | P3 later | everyday work | has | not yet tried |  |
| SetLayerToObject | P3 later | everyday work | has | run in the app |  |
| SetLinetype | P3 later | everyday work | has | automated test |  |
| SetLinetypeScale | P3 later | display and interface | has | not yet tried |  |
| SetMaximizedViewport | P3 later | display and interface | has | run in the app |  |
| SetMeshSurfaceParameters | P3 later | meshes | has | automated test |  |
| SetObjectDisplayMode | P3 later | display and interface | has | automated test |  |
| SetObjectName | P3 later | everyday work | has | automated test |  |
| SetOneDaySunAnimation | P3 later | rendering | has | automated test |  |
| SetOrtho | P3 later | display and interface | has | run in the app |  |
| SetPathAnimation | P3 later | rendering | has | automated test |  |
| SetPerFaceColorByFacePack | P3 later | meshes | has | not yet tried |  |
| SetPlanar | P3 later | everyday work | has | run in the app |  |
| SetPt | P3 later | everyday work | has | automated test |  |
| SetRedrawOff | P3 later | display and interface | has | run in the app |  |
| SetRedrawOn | P3 later | display and interface | has | run in the app |  |
| SetSeasonalSunAnimation | P3 later | rendering | has | automated test |  |
| SetSnap | P3 later | display and interface | has | run in the app |  |
| SetSpotlightToView | P3 later | rendering | has | run in the app |  |
| SetTurntableAnimation | P3 later | rendering | has | automated test |  |
| SetUserText | P3 later | everyday work | has | run in the app |  |
| SetView | P3 later | display and interface | has | run in the app |  |
| SetViewFocusDistance | P3 later | display and interface | has | not yet tried |  |
| SetViewToSpotlight | P3 later | rendering | has | run in the app |  |
| SetWorkingFolder | P3 later | file and settings | has | run in the app |  |
| SetZoomExtentsBorder | P3 later | display and interface | has | run in the app |  |
| Shade | P3 later | display and interface | has | run in the app |  |
| ShadeSelected | P3 later | display and interface | has | run in the app |  |
| Shear | P3 later | everyday work | has | run in the app | missing: shears in the construction plane |
| ShortPath | P3 later | everyday work | has | automated test |  |
| Show | P3 later | display and interface | has | tested in app by hand |  |
| ShowDir | P3 later | display and interface | has | tested in app by hand |  |
| ShowDirOff | P3 later | display and interface | has | run in the app |  |
| ShowEdgesOff | P3 later | display and interface | has | run in the app |  |
| ShowEnds | P3 later | display and interface | has | run in the app |  |
| ShowEndsOff | P3 later | display and interface | has | run in the app |  |
| ShowInDetail | P3 later | display and interface | has | automated test |  |
| ShowLayersInDetail | P3 later | display and interface | has | not yet tried |  |
| ShowOsnap | P3 later | display and interface | has | run in the app |  |
| ShowPt | P3 later | display and interface | has | run in the app |  |
| ShowRenderMesh | P3 later | meshes | has | run in the app |  |
| ShowSelected | P3 later | display and interface | has | tested in app by hand |  |
| ShowSelectedInDetail | P3 later | display and interface | has | not yet tried |  |
| ShowToolbar | P3 later | display and interface | has | run in the app |  |
| ShowZBuffer | P3 later | rendering | has | run in the app |  |
| ShrinkWrap | P3 later | meshes | has | automated test |  |
| SimplifyCrv | P3 later | everyday work | has | run in the app |  |
| Sketch | P3 later | everyday work | has | run in the app |  |
| Slab | P3 later | everyday work | has | run in the app |  |
| Slide | P3 later | SubD | has | automated test |  |
| SmartTrack | P3 later | display and interface | has | run in the app |  |
| Smooth | P3 later | everyday work | has | automated test |  |
| Snap | P3 later | display and interface | has | run in the app |  |
| Snapshots | P3 later | rendering | has | automated test |  |
| SnapSize | P3 later | display and interface | has | run in the app |  |
| SnapToLocked | P3 later | display and interface | has | run in the app |  |
| SnapToMeshes | P3 later | meshes | has | run in the app |  |
| SnapToMeshObject | P3 later | meshes | has | run in the app |  |
| SnapToOccluded | P3 later | display and interface | has | run in the app |  |
| SnapToSubDObject | P3 later | SubD | has | run in the app |  |
| SoftEditCrv | P3 later | everyday work | has | not yet tried |  |
| SoftEditSrf | P3 later | everyday work | has | not yet tried |  |
| SoftMove | P3 later | everyday work | has | automated test |  |
| SoftTransform | P3 later | everyday work | has | automated test |  |
| SolidPtOn | P3 later | everyday work | has | run in the app |  |
| SphereTangentToThreeSurfaces | P3 later | everyday work | has | automated test |  |
| SplitDisjointMesh | P3 later | meshes | has | not yet tried |  |
| SplitMeshEdge | P3 later | meshes | has | not yet tried |  |
| SplitMeshWithCurve | P3 later | meshes | has | not yet tried |  |
| SplitRefitSurface | P3 later | everyday work | has | automated test |  |
| SplitViewportHorizontal | P3 later | display and interface | has | run in the app |  |
| SplitViewportVertical | P3 later | display and interface | has | run in the app |  |
| Splop | P3 later | everyday work | has | automated test |  |
| Spotlight | P3 later | rendering | has | automated test |  |
| SquishBack | P3 later | everyday work | has | automated test |  |
| SquishInfo | P3 later | everyday work | has | automated test |  |
| SrfSeam | P3 later | everyday work | has | automated test |  |
| STEPTree | P3 later | file and settings | has | automated test |  |
| StepUnitsAndTolerance | P3 later | file and settings | has | automated test |  |
| Stitch | P3 later | SubD | has | automated test |  |
| Stretch | P3 later | everyday work | has | automated test |  |
| SubCrv | P3 later | everyday work | has | run in the app |  |
| SubDBox | P3 later | SubD | has | automated test |  |
| SubDCone | P3 later | SubD | has | automated test |  |
| SubDCrease | P3 later | SubD | has | automated test |  |
| SubDCylinder | P3 later | SubD | has | automated test |  |
| SubDDisplayToggle | P3 later | SubD | has | automated test |  |
| SubDEllipsoid | P3 later | SubD | has | automated test |  |
| SubDExpandEdges | P3 later | SubD | has | automated test |  |
| SubDFaceEdgeVertexToggle | P3 later | SubD | has | run in the app |  |
| SubDivide | P3 later | SubD | has | automated test |  |
| SubDLoft | P3 later | SubD | has | automated test |  |
| SubDPlane | P3 later | SubD | has | automated test |  |
| SubDSphere | P3 later | SubD | has | automated test |  |
| SubDSpinEdge | P3 later | SubD | has | automated test |  |
| SubDSweep1 | P3 later | SubD | has | automated test |  |
| SubDSweep2 | P3 later | SubD | has | automated test |  |
| SubDTorus | P3 later | SubD | has | automated test |  |
| SubDTruncatedCone | P3 later | SubD | has | automated test |  |
| SubDUnfriend | P3 later | SubD | has | automated test |  |
| Sun | P3 later | rendering | has | automated test |  |
| SwapMeshEdge | P3 later | meshes | has | not yet tried |  |
| SwapView | P3 later | display and interface | has | run in the app |  |
| Symmetry | P3 later | SubD | has | automated test |  |
| SynchronizeCPlanes | P3 later | display and interface | has | run in the app |  |
| SynchronizeRenderColors | P3 later | rendering | has | automated test |  |
| SynchronizeViews | P3 later | display and interface | has | run in the app |  |
| SystemInfo | P3 later | not applicable | not applicable |  | Rhino's support report for McNeel; Akriti shows its version and graphics on start |
| TextObject | P3 later | everyday work | has | automated test |  |
| ThicknessAnalysis | P3 later | everyday work | has | automated test |  |
| ThicknessAnalysisOff | P3 later | display and interface | has | automated test |  |
| TiltView | P3 later | display and interface | has | run in the app |  |
| ToggleFloatingViewport | P3 later | display and interface | has | run in the app |  |
| ToggleLeftSidebar | P3 later | display and interface | has | run in the app |  |
| ToggleRenderMesh | P3 later | meshes | has | run in the app |  |
| ToggleRightSidebar | P3 later | display and interface | has | run in the app |  |
| ToNURBS | P3 later | SubD | has | automated test |  |
| Toolbar | P3 later | display and interface | has | run in the app |  |
| ToolbarLock | P3 later | display and interface | has | run in the app |  |
| ToolbarReset | P3 later | display and interface | has | run in the app |  |
| ToSubD | P3 later | SubD | has | automated test |  |
| TriangulateMesh | P3 later | meshes | has | not yet tried |  |
| TriangulateNonPlanarQuads | P3 later | meshes | has | not yet tried |  |
| TriangulateRenderMeshes | P3 later | meshes | has | run in the app |  |
| TruncatedCone | P3 later | everyday work | has | run in the app |  |
| TruncatedPyramid | P3 later | everyday work | has | run in the app |  |
| Tube | P3 later | everyday work | has | run in the app |  |
| Turntable | P3 later | rendering | has | run in the app |  |
| Tutorials | P3 later | not applicable | not applicable |  | opens McNeel's Rhino tutorial website |
| TweenCurves | P3 later | everyday work | has | automated test |  |
| TweenSurfaces | P3 later | everyday work | has | automated test |  |
| Undo | P3 later | everyday work | has | run in the app |  |
| UndoMultiple | P3 later | everyday work | has | automated test |  |
| UndoSelected | P3 later | everyday work | has | automated test |  |
| UndoView | P3 later | display and interface | has | tested in app by hand |  |
| Ungroup | P3 later | everyday work | has | run in the app |  |
| UngroupAll | P3 later | everyday work | has | run in the app |  |
| UnifyMeshNormals | P3 later | meshes | has | not yet tried |  |
| Unisolate | P3 later | display and interface | has | run in the app |  |
| UnisolateLock | P3 later | display and interface | has | run in the app |  |
| UnjoinEdge | P3 later | everyday work | has | automated test |  |
| Unlock | P3 later | display and interface | has | tested in app by hand |  |
| UnlockSelected | P3 later | display and interface | has | run in the app |  |
| UnpackTextures | P3 later | rendering | has | automated test |  |
| UnrollSrfUV | P3 later | everyday work | has | tested in app by hand | as UnrollSrf |
| UntrimBorder | P3 later | everyday work | has | automated test |  |
| UntrimHoles | P3 later | everyday work | has | run in the app |  |
| Unweld | P3 later | meshes | has | not yet tried |  |
| UnweldEdge | P3 later | meshes | has | not yet tried |  |
| UnweldVertex | P3 later | meshes | has | not yet tried |  |
| Unwrap | P3 later | rendering | has | tested in app by hand |  |
| UpdateClippingDrawings | P3 later | everyday work | has | automated test |  |
| UpdatePlugins | P3 later | not applicable | not applicable |  | updates Rhino plug-ins from McNeel's servers |
| UseExtrusions | P3 later | everyday work | has | not yet tried |  |
| UVEditor | P3 later | rendering | has | tested in app by hand |  |
| VariableBlendSrf | P3 later | everyday work | has | not yet tried |  |
| VariableChamferSrf | P3 later | everyday work | has | not yet tried |  |
| VariableFilletSrf | P3 later | everyday work | has | not yet tried |  |
| VariableOffsetSrf | P3 later | everyday work | has | automated test |  |
| ViewCaptureToClipboard | P3 later | display and interface | has | run in the app |  |
| ViewCaptureToFile | P3 later | display and interface | has | run in the app |  |
| ViewClippingSections | P3 later | everyday work | has | run in the app |  |
| ViewFirstFrame | P3 later | rendering | has | run in the app |  |
| ViewFrameNumber | P3 later | rendering | has | run in the app |  |
| ViewLastFrame | P3 later | rendering | has | run in the app |  |
| ViewNextFrame | P3 later | rendering | has | run in the app |  |
| ViewportProperties | P3 later | display and interface | has | run in the app |  |
| ViewportTabs | P3 later | display and interface | has | run in the app |  |
| ViewPreviousFrame | P3 later | rendering | has | run in the app |  |
| VolumeCentroid | P3 later | everyday work | has | run in the app |  |
| VolumeMoments | P3 later | everyday work | has | run in the app |  |
| WalkAbout | P3 later | display and interface | has | run in the app |  |
| WebBrowser | P3 later | not applicable | not applicable |  | opens Rhino's built-in web browser panel |
| Weight | P3 later | everyday work | has | automated test |  |
| Weld | P3 later | meshes | has | automated test |  |
| WeldEdge | P3 later | meshes | has | not yet tried |  |
| WeldVertices | P3 later | meshes | has | not yet tried |  |
| What | P3 later | everyday work | has | run in the app |  |
| WindowLayout | P3 later | display and interface | has | run in the app |  |
| WireCut | P3 later | everyday work | has | automated test |  |
| Worksession | P3 later | file and settings | has | automated test |  |
| ZebraOff | P3 later | display and interface | has | run in the app |  |
| Zoom | P3 later | display and interface | has | run in the app |  |
| Zoom1To1Calibrate | P3 later | display and interface | has | run in the app |  |
| ZoomEnds | P3 later | display and interface | has | run in the app |  |
| ZoomLens | P3 later | display and interface | has | run in the app |  |
| ZoomNaked | P3 later | display and interface | has | run in the app |  |
| ZoomNonManifold | P3 later | meshes | has | run in the app |  |
