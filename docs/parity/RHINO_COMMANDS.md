# Rhino command parity

Build order for matching Rhino. Names come from McNeel's public Rhino 8 command reference (A to ShowRenderMesh read from the page; the rest of S to Z written from memory and still to be checked against that page). Nothing here comes from Rhino's code, help text or icons.

Status: **has** means Akriti has a command of that name (or a Rhino alias). **partial** means a related Akriti command covers part of it. **lacks** means nothing yet. The last column says how the Akriti command was checked: by hand with the mouse in the running app, run in the app from its command line, by an automated test, or not yet tried. A "has" is not a claim that every Rhino option is there.

Totals: 1012 Rhino commands listed. has 138, partial 13, lacks 861.

| Priority | has | partial | lacks |
|---|---|---|---|
| P1 surfaces | 69 | 0 | 29 |
| P2 modelling | 49 | 1 | 36 |
| P3 later | 20 | 12 | 796 |

| Rhino command | Priority | Status | Checked | Note |
|---|---|---|---|---|
| ApplyCrv | P1 surfaces | lacks |  |  |
| ArraySrf | P1 surfaces | lacks |  |  |
| BlendSrf | P1 surfaces | has | tested in app by hand |  |
| Bridge | P1 surfaces | lacks |  |  |
| Cap | P1 surfaces | has | not yet tried |  |
| ChamferSrf | P1 surfaces | has | automated test |  |
| ChangeDegree | P1 surfaces | has | automated test |  |
| ConnectSrf | P1 surfaces | lacks |  |  |
| Contour | P1 surfaces | has | run in the app |  |
| CreateUVCrv | P1 surfaces | has | automated test |  |
| CurvatureAnalysis | P1 surfaces | lacks |  |  |
| CurveThroughSrfControlPt | P1 surfaces | lacks |  |  |
| DevLoft | P1 surfaces | lacks |  |  |
| DraftAngleAnalysis | P1 surfaces | has | tested in app by hand |  |
| Drape | P1 surfaces | lacks |  |  |
| DupBorder | P1 surfaces | has | run in the app |  |
| DupEdge | P1 surfaces | has | run in the app |  |
| DupFaceBorder | P1 surfaces | has | automated test |  |
| EdgeContinuity | P1 surfaces | lacks |  |  |
| EdgeSrf | P1 surfaces | has | run in the app |  |
| EMap | P1 surfaces | has | not yet tried |  |
| EvaluateUVPt | P1 surfaces | has | automated test |  |
| Explode | P1 surfaces | has | not yet tried |  |
| ExtendSrf | P1 surfaces | has | run in the app |  |
| ExtractIsocurve | P1 surfaces | has | run in the app |  |
| ExtractSrf | P1 surfaces | has | tested in app by hand |  |
| ExtrudeCrv | P1 surfaces | has | automated test |  |
| ExtrudeCrvAlongCrv | P1 surfaces | has | not yet tried |  |
| ExtrudeCrvTapered | P1 surfaces | has | run in the app |  |
| ExtrudeCrvToPoint | P1 surfaces | has | tested in app by hand |  |
| ExtrudeSrf | P1 surfaces | has | automated test |  |
| ExtrudeSrfAlongCrv | P1 surfaces | has | automated test |  |
| ExtrudeSrfTapered | P1 surfaces | has | automated test |  |
| ExtrudeSrfToPoint | P1 surfaces | has | automated test |  |
| FilletSrf | P1 surfaces | has | automated test |  |
| FilletSrfCrv | P1 surfaces | lacks |  |  |
| FilletSrfToRail | P1 surfaces | lacks |  |  |
| Fin | P1 surfaces | has | tested in app by hand |  |
| FitCurveToSurface | P1 surfaces | lacks |  |  |
| FitSrf | P1 surfaces | lacks |  |  |
| FlattenSrf | P1 surfaces | lacks |  |  |
| Flip | P1 surfaces | has | run in the app |  |
| FlowAlongSrf | P1 surfaces | lacks |  |  |
| Heightfield | P1 surfaces | has | tested in app by hand |  |
| InsertEdge | P1 surfaces | lacks |  |  |
| InsertKnot | P1 surfaces | has | automated test |  |
| InterpCrvOnSrf | P1 surfaces | has | automated test |  |
| Intersect | P1 surfaces | has | tested in app by hand |  |
| IntersectTwoSets | P1 surfaces | has | not yet tried |  |
| Join | P1 surfaces | has | not yet tried |  |
| JoinEdge | P1 surfaces | lacks |  |  |
| Loft | P1 surfaces | has | automated test |  |
| MakeNonPeriodic | P1 surfaces | has | automated test |  |
| MakePeriodic | P1 surfaces | has | automated test |  |
| MatchSrf | P1 surfaces | has | tested in app by hand |  |
| MergeAllEdges | P1 surfaces | has | automated test |  |
| MergeEdge | P1 surfaces | lacks |  |  |
| MergeSrf | P1 surfaces | has | automated test |  |
| MultiPipe | P1 surfaces | lacks |  |  |
| NetworkSrf | P1 surfaces | has | run in the app |  |
| OffsetSrf | P1 surfaces | has | not yet tried |  |
| OrientOnSrf | P1 surfaces | lacks |  |  |
| Patch | P1 surfaces | has | run in the app |  |
| Pipe | P1 surfaces | has | not yet tried |  |
| PlanarSrf | P1 surfaces | has | not yet tried |  |
| Plane | P1 surfaces | has | run in the app |  |
| Project | P1 surfaces | has | automated test |  |
| ProjectToCPlane | P1 surfaces | has | not yet tried |  |
| Pull | P1 surfaces | has | automated test |  |
| RailRevolve | P1 surfaces | has | run in the app |  |
| Rebuild | P1 surfaces | has | run in the app |  |
| RebuildEdges | P1 surfaces | has | automated test |  |
| RebuildUV | P1 surfaces | has | automated test |  |
| RefitTrim | P1 surfaces | lacks |  |  |
| RemoveKnot | P1 surfaces | has | automated test |  |
| Reparameterize | P1 surfaces | lacks |  |  |
| ReplaceEdge | P1 surfaces | lacks |  |  |
| Revolve | P1 surfaces | has | not yet tried |  |
| Ribbon | P1 surfaces | has | automated test |  |
| Section | P1 surfaces | has | not yet tried |  |
| SetSurfaceTangent | P1 surfaces | lacks |  |  |
| ShowEdges | P1 surfaces | has | tested in app by hand |  |
| ShrinkTrimmedSrf | P1 surfaces | has | run in the app |  |
| ShrinkTrimmedSrfToEdge | P1 surfaces | lacks |  |  |
| Silhouette | P1 surfaces | lacks |  |  |
| Smash | P1 surfaces | lacks |  |  |
| Split | P1 surfaces | has | run in the app |  |
| SplitEdge | P1 surfaces | lacks |  |  |
| SplitFace | P1 surfaces | lacks |  |  |
| SrfPt | P1 surfaces | has | run in the app |  |
| SrfPtGrid | P1 surfaces | has | automated test |  |
| Sweep1 | P1 surfaces | has | not yet tried |  |
| Sweep2 | P1 surfaces | has | tested in app by hand |  |
| Trim | P1 surfaces | has | tested in app by hand |  |
| UnrollSrf | P1 surfaces | has | tested in app by hand |  |
| Untrim | P1 surfaces | has | run in the app |  |
| UntrimAll | P1 surfaces | has | automated test |  |
| Zebra | P1 surfaces | has | tested in app by hand |  |
| Align | P2 modelling | lacks |  |  |
| Angle | P2 modelling | lacks |  |  |
| Arc | P2 modelling | has | run in the app |  |
| ArcBlend | P2 modelling | lacks |  |  |
| Area | P2 modelling | has | automated test |  |
| Array | P2 modelling | has | not yet tried | as ArrayLinear |
| ArrayCrv | P2 modelling | lacks |  |  |
| ArrayLinear | P2 modelling | has | not yet tried |  |
| ArrayPolar | P2 modelling | has | not yet tried |  |
| Bend | P2 modelling | lacks |  |  |
| BlendCrv | P2 modelling | lacks |  |  |
| BlendEdge | P2 modelling | lacks |  |  |
| Boolean2Objects | P2 modelling | lacks |  |  |
| BooleanDifference | P2 modelling | has | automated test |  |
| BooleanIntersection | P2 modelling | has | not yet tried |  |
| BooleanSplit | P2 modelling | lacks |  |  |
| BooleanUnion | P2 modelling | has | automated test |  |
| BoundingBox | P2 modelling | has | not yet tried |  |
| Box | P2 modelling | has | automated test |  |
| Cage | P2 modelling | lacks |  |  |
| Catenary | P2 modelling | lacks |  |  |
| Chamfer | P2 modelling | has | not yet tried | as ChamferEdge |
| ChamferEdge | P2 modelling | has | not yet tried |  |
| Circle | P2 modelling | has | run in the app |  |
| CloseCrv | P2 modelling | lacks |  |  |
| Cone | P2 modelling | has | not yet tried |  |
| Conic | P2 modelling | lacks |  |  |
| Copy | P2 modelling | has | not yet tried |  |
| CPlane | P2 modelling | has | automated test |  |
| CreateSolid | P2 modelling | lacks |  |  |
| Curve | P2 modelling | has | automated test |  |
| CurveBoolean | P2 modelling | lacks |  |  |
| Cylinder | P2 modelling | has | automated test |  |
| Dim | P2 modelling | has | automated test |  |
| DimAligned | P2 modelling | has | automated test |  |
| DimAngle | P2 modelling | has | automated test |  |
| DimDiameter | P2 modelling | has | automated test |  |
| DimRadius | P2 modelling | has | automated test |  |
| Dir | P2 modelling | lacks |  |  |
| Distance | P2 modelling | has | not yet tried |  |
| Divide | P2 modelling | lacks |  |  |
| Ellipse | P2 modelling | has | not yet tried |  |
| Ellipsoid | P2 modelling | lacks |  |  |
| Extend | P2 modelling | has | automated test |  |
| Fillet | P2 modelling | has | not yet tried | as FilletEdge |
| FilletEdge | P2 modelling | has | not yet tried |  |
| FitCrv | P2 modelling | lacks |  |  |
| Flow | P2 modelling | lacks |  |  |
| Hatch | P2 modelling | has | automated test |  |
| Helix | P2 modelling | lacks |  |  |
| Hyperbola | P2 modelling | lacks |  |  |
| InterpCrv | P2 modelling | has | run in the app |  |
| Leader | P2 modelling | has | automated test |  |
| Length | P2 modelling | has | not yet tried |  |
| Line | P2 modelling | has | run in the app |  |
| Lines | P2 modelling | lacks |  |  |
| Make2D | P2 modelling | has | not yet tried |  |
| MatchCrvDir | P2 modelling | lacks |  |  |
| Mirror | P2 modelling | has | not yet tried |  |
| Move | P2 modelling | has | automated test |  |
| MoveFace | P2 modelling | lacks |  |  |
| Offset | P2 modelling | has | not yet tried |  |
| OffsetCrvOnSrf | P2 modelling | lacks |  |  |
| Orient | P2 modelling | lacks |  |  |
| Orient3Pt | P2 modelling | lacks |  |  |
| Parabola | P2 modelling | lacks |  |  |
| Point | P2 modelling | has | automated test |  |
| Points | P2 modelling | lacks |  |  |
| Polygon | P2 modelling | has | not yet tried |  |
| Polyline | P2 modelling | has | automated test |  |
| Pyramid | P2 modelling | lacks |  |  |
| Rectangle | P2 modelling | has | run in the app |  |
| Rotate | P2 modelling | has | automated test |  |
| Rotate3D | P2 modelling | lacks |  |  |
| Scale | P2 modelling | has | automated test |  |
| Scale1D | P2 modelling | has | not yet tried |  |
| Scale2D | P2 modelling | partial |  | Scale (uniform only) |
| ScaleNU | P2 modelling | lacks |  |  |
| Shell | P2 modelling | has | not yet tried |  |
| Sphere | P2 modelling | has | run in the app |  |
| Spiral | P2 modelling | lacks |  |  |
| Taper | P2 modelling | lacks |  |  |
| Text | P2 modelling | has | automated test |  |
| Torus | P2 modelling | has | not yet tried |  |
| Twist | P2 modelling | lacks |  |  |
| Volume | P2 modelling | has | automated test |  |
| 3DFace | P3 later | lacks |  |  |
| 3View | P3 later | lacks |  |  |
| 4View | P3 later | partial |  | four views by default |
| About | P3 later | lacks |  |  |
| AcadSchemes | P3 later | lacks |  |  |
| AddGuide | P3 later | lacks |  |  |
| AddMissingBlockAttributeKeys | P3 later | lacks |  |  |
| AddNextU | P3 later | lacks |  |  |
| AddNextV | P3 later | lacks |  |  |
| AddNgonsToMesh | P3 later | lacks |  |  |
| AddObjectsToBlock | P3 later | lacks |  |  |
| AddPrevU | P3 later | lacks |  |  |
| AddPrevV | P3 later | lacks |  |  |
| AddToGroup | P3 later | lacks |  |  |
| Alerter | P3 later | lacks |  |  |
| AlignProfiles | P3 later | lacks |  |  |
| AlignVertices | P3 later | lacks |  |  |
| ApplyBoxMapping | P3 later | lacks |  |  |
| ApplyCurves | P3 later | lacks |  |  |
| ApplyCustomMapping | P3 later | lacks |  |  |
| ApplyCylindricalMapping | P3 later | lacks |  |  |
| ApplyMesh | P3 later | lacks |  |  |
| ApplyMeshUVN | P3 later | lacks |  |  |
| ApplyOcsMapping | P3 later | lacks |  |  |
| ApplyPlanarMapping | P3 later | lacks |  |  |
| ApplySphericalMapping | P3 later | lacks |  |  |
| ApplySurfaceMapping | P3 later | lacks |  |  |
| AreaCentroid | P3 later | lacks |  |  |
| AreaMoments | P3 later | lacks |  |  |
| ArrayCrvOnSrf | P3 later | lacks |  |  |
| ArrayHole | P3 later | lacks |  |  |
| ArrayHolePolar | P3 later | lacks |  |  |
| Arrowhead | P3 later | lacks |  |  |
| AssignBlankTexture | P3 later | lacks |  |  |
| AttachGHSData | P3 later | lacks |  |  |
| Audit | P3 later | lacks |  |  |
| Audit3dmFile | P3 later | lacks |  |  |
| AutoAlignCPlane | P3 later | lacks |  |  |
| AutomaticSubDFromMesh | P3 later | lacks |  |  |
| Autosave | P3 later | lacks |  |  |
| BackgroundBitmap | P3 later | lacks |  |  |
| Bake | P3 later | lacks |  |  |
| BakeMapping | P3 later | lacks |  |  |
| BatchRenderNamedViews | P3 later | lacks |  |  |
| Bevel | P3 later | lacks |  |  |
| Blend | P3 later | lacks |  |  |
| Block | P3 later | lacks |  |  |
| BlockEdit | P3 later | lacks |  |  |
| BlockManager | P3 later | lacks |  |  |
| BlockResetScale | P3 later | lacks |  |  |
| Boss | P3 later | lacks |  |  |
| Bounce | P3 later | lacks |  |  |
| BoxEdit | P3 later | lacks |  |  |
| BringForward | P3 later | lacks |  |  |
| BringToFront | P3 later | lacks |  |  |
| BringViewportToTop | P3 later | lacks |  |  |
| CageEdit | P3 later | lacks |  |  |
| Calc | P3 later | lacks |  |  |
| CalcRPN | P3 later | lacks |  |  |
| Camera | P3 later | lacks |  |  |
| Cancel | P3 later | lacks |  |  |
| Centermark | P3 later | lacks |  |  |
| ChangeLayer | P3 later | has | not yet tried |  |
| ChangeSpace | P3 later | lacks |  |  |
| ChangeToCurrentLayer | P3 later | lacks |  |  |
| Check | P3 later | lacks |  |  |
| CheckInLicense | P3 later | lacks |  |  |
| CheckNewObjects | P3 later | lacks |  |  |
| CheckOutLicense | P3 later | lacks |  |  |
| Clash | P3 later | lacks |  |  |
| ClearAllMeshes | P3 later | lacks |  |  |
| ClearAllObjectDisplayModes | P3 later | lacks |  |  |
| ClearAnalysisMeshes | P3 later | lacks |  |  |
| ClearClippingSections | P3 later | lacks |  |  |
| ClearDrawOrder | P3 later | lacks |  |  |
| ClearUndo | P3 later | lacks |  |  |
| ClippingDrawings | P3 later | lacks |  |  |
| ClippingPlane | P3 later | lacks |  |  |
| ClippingPlaneProperties | P3 later | lacks |  |  |
| ClippingSections | P3 later | lacks |  |  |
| CloseRenderWindow | P3 later | lacks |  |  |
| ClosestPt | P3 later | lacks |  |  |
| CloseViewport | P3 later | lacks |  |  |
| CollapseMeshEdge | P3 later | lacks |  |  |
| CollapseMeshFace | P3 later | lacks |  |  |
| CollapseMeshFacesByArea | P3 later | lacks |  |  |
| CollapseMeshFacesByAspectRatio | P3 later | lacks |  |  |
| CollapseMeshFacesByEdgeLength | P3 later | lacks |  |  |
| CollapseMeshVertex | P3 later | lacks |  |  |
| CommandHelp | P3 later | lacks |  |  |
| CommandHistory | P3 later | lacks |  |  |
| CommandList | P3 later | lacks |  |  |
| CommandPrompt | P3 later | lacks |  |  |
| Commands | P3 later | lacks |  |  |
| ComputeVertexColors | P3 later | lacks |  |  |
| Connect | P3 later | lacks |  |  |
| Containers | P3 later | lacks |  |  |
| ContentFilter | P3 later | lacks |  |  |
| ContinueCurve | P3 later | lacks |  |  |
| ContinueInterpCrv | P3 later | lacks |  |  |
| Convert | P3 later | lacks |  |  |
| ConvertDots | P3 later | lacks |  |  |
| ConvertExtrusion | P3 later | lacks |  |  |
| ConvertTextToBlockAttribute | P3 later | lacks |  |  |
| ConvertToBeziers | P3 later | lacks |  |  |
| ConvertToSingleSpans | P3 later | lacks |  |  |
| CopyCPlaneSettingsToAll | P3 later | lacks |  |  |
| CopyCPlaneToAll | P3 later | lacks |  |  |
| CopyHole | P3 later | lacks |  |  |
| CopyLayout | P3 later | lacks |  |  |
| CopyLinkedBlockDefinition | P3 later | lacks |  |  |
| CopyRenderWindowToClipboard | P3 later | lacks |  |  |
| CopyToClipboard | P3 later | lacks |  |  |
| CopyToLayer | P3 later | lacks |  |  |
| CopyViewportToDetail | P3 later | lacks |  |  |
| Crease | P3 later | lacks |  |  |
| CreaseSplitting | P3 later | lacks |  |  |
| CreateRegions | P3 later | lacks |  |  |
| CreateUniqueBlock | P3 later | lacks |  |  |
| Crv2View | P3 later | lacks |  |  |
| CrvDeviation | P3 later | lacks |  |  |
| CrvEnd | P3 later | lacks |  |  |
| CrvSeam | P3 later | lacks |  |  |
| CrvStart | P3 later | lacks |  |  |
| CSec | P3 later | lacks |  |  |
| CullControlPolygon | P3 later | lacks |  |  |
| CullDegenerateMeshFaces | P3 later | lacks |  |  |
| Curvature | P3 later | lacks |  |  |
| CurvatureAnalysisOff | P3 later | lacks |  |  |
| CurvatureGraph | P3 later | has | tested in app by hand |  |
| CurvatureGraphOff | P3 later | has | not yet tried |  |
| CurveThroughPolyline | P3 later | lacks |  |  |
| CurveThroughPt | P3 later | lacks |  |  |
| Cut | P3 later | lacks |  |  |
| CutPlane | P3 later | lacks |  |  |
| CutVolume | P3 later | lacks |  |  |
| DecimalPoint | P3 later | lacks |  |  |
| Delete | P3 later | has | not yet tried |  |
| DeleteFaces | P3 later | lacks |  |  |
| DeleteMeshNgons | P3 later | lacks |  |  |
| DeleteSubCrv | P3 later | lacks |  |  |
| Detail | P3 later | lacks |  |  |
| Diameter | P3 later | lacks |  |  |
| DigBeep | P3 later | lacks |  |  |
| DigCalibrate | P3 later | lacks |  |  |
| DigCamera | P3 later | lacks |  |  |
| DigClick | P3 later | lacks |  |  |
| DigDisconnect | P3 later | lacks |  |  |
| Digitize | P3 later | lacks |  |  |
| DigLine | P3 later | lacks |  |  |
| DigPause | P3 later | lacks |  |  |
| DigScale | P3 later | lacks |  |  |
| DigSection | P3 later | lacks |  |  |
| DigSketch | P3 later | lacks |  |  |
| DimArea | P3 later | lacks |  |  |
| DimCreaseAngle | P3 later | lacks |  |  |
| DimCurveLength | P3 later | lacks |  |  |
| DimOrdinate | P3 later | lacks |  |  |
| DimRecenterText | P3 later | lacks |  |  |
| DimRotated | P3 later | lacks |  |  |
| DimVolume | P3 later | lacks |  |  |
| DirectionalLight | P3 later | lacks |  |  |
| DisableClippingPlane | P3 later | lacks |  |  |
| DisableOsnap | P3 later | lacks |  |  |
| DisplayCommandPrompt | P3 later | lacks |  |  |
| DisplayProperties | P3 later | lacks |  |  |
| Distribute | P3 later | lacks |  |  |
| DivideAlongCreases | P3 later | lacks |  |  |
| DocumentProperties | P3 later | lacks |  |  |
| DocumentPropertiesPage | P3 later | lacks |  |  |
| DocumentText | P3 later | lacks |  |  |
| DollyZoom | P3 later | lacks |  |  |
| Domain | P3 later | lacks |  |  |
| Dot | P3 later | lacks |  |  |
| DownloadLibraryTextures | P3 later | lacks |  |  |
| DraftAngleAnalysisOff | P3 later | has | not yet tried |  |
| DraftAnglePoint | P3 later | lacks |  |  |
| DragCopy | P3 later | lacks |  |  |
| DragMode | P3 later | lacks |  |  |
| DragStrength | P3 later | lacks |  |  |
| DrapePt | P3 later | lacks |  |  |
| DupAnnotationStyle | P3 later | lacks |  |  |
| DupLayer | P3 later | lacks |  |  |
| DupMeshEdge | P3 later | lacks |  |  |
| DupMeshHoleBoundary | P3 later | lacks |  |  |
| EarthAnchorPoint | P3 later | lacks |  |  |
| Echo | P3 later | lacks |  |  |
| EditClippingDrawings | P3 later | lacks |  |  |
| EditLightByHighlight | P3 later | lacks |  |  |
| EditLightByLooking | P3 later | lacks |  |  |
| EditPtOn | P3 later | lacks |  |  |
| EditPythonScript | P3 later | lacks |  |  |
| EditScript | P3 later | lacks |  |  |
| EMapOff | P3 later | has | not yet tried |  |
| EnableClippingPlane | P3 later | lacks |  |  |
| EndBulge | P3 later | lacks |  |  |
| Enter | P3 later | lacks |  |  |
| EnterEnd | P3 later | lacks |  |  |
| Environments | P3 later | lacks |  |  |
| EvaluatePt | P3 later | lacks |  |  |
| Exit | P3 later | lacks |  |  |
| ExplodeBlock | P3 later | lacks |  |  |
| Export | P3 later | partial |  | File > Export |
| ExportBitmaps | P3 later | lacks |  |  |
| ExportClippingDrawings | P3 later | lacks |  |  |
| ExportClippingSectionInfo | P3 later | lacks |  |  |
| ExportLinkedBlocks | P3 later | lacks |  |  |
| ExportRuiFile | P3 later | lacks |  |  |
| ExportWithOrigin | P3 later | lacks |  |  |
| ExtendCrvOnSrf | P3 later | lacks |  |  |
| ExtendDynamic | P3 later | lacks |  |  |
| ExtractAnalysisMesh | P3 later | lacks |  |  |
| ExtractBadSrf | P3 later | lacks |  |  |
| ExtractClippingSections | P3 later | lacks |  |  |
| ExtractClippingSlices | P3 later | lacks |  |  |
| ExtractConnectedMeshFaces | P3 later | lacks |  |  |
| ExtractControlPolygon | P3 later | lacks |  |  |
| ExtractCurvatureGraph | P3 later | lacks |  |  |
| ExtractCustomMappingObject | P3 later | lacks |  |  |
| ExtractDuplicateMeshFaces | P3 later | lacks |  |  |
| ExtractLineTypeSegments | P3 later | lacks |  |  |
| ExtractMeshEdges | P3 later | lacks |  |  |
| ExtractMeshFaces | P3 later | lacks |  |  |
| ExtractMeshFacesByArea | P3 later | lacks |  |  |
| ExtractMeshFacesByAspectRatio | P3 later | lacks |  |  |
| ExtractMeshFacesByDraftAngle | P3 later | lacks |  |  |
| ExtractMeshFacesByEdgeLength | P3 later | lacks |  |  |
| ExtractMeshPart | P3 later | lacks |  |  |
| ExtractNonManifoldMeshEdges | P3 later | lacks |  |  |
| ExtractOriginalCaptives | P3 later | lacks |  |  |
| ExtractPipedCurve | P3 later | lacks |  |  |
| ExtractPt | P3 later | lacks |  |  |
| ExtractRenderMesh | P3 later | lacks |  |  |
| ExtractSubCrv | P3 later | lacks |  |  |
| ExtractUVMesh | P3 later | lacks |  |  |
| ExtractWireframe | P3 later | lacks |  |  |
| ExtrudeMesh | P3 later | lacks |  |  |
| ExtrudeSubD | P3 later | lacks |  |  |
| Fair | P3 later | lacks |  |  |
| FileExplorer | P3 later | lacks |  |  |
| Fill | P3 later | lacks |  |  |
| FilletCorners | P3 later | lacks |  |  |
| FillMeshHole | P3 later | lacks |  |  |
| FillMeshHoles | P3 later | lacks |  |  |
| FindText | P3 later | lacks |  |  |
| FixedLengthCrvEdit | P3 later | lacks |  |  |
| FlatShade | P3 later | lacks |  |  |
| FoldFace | P3 later | lacks |  |  |
| Fullscreen | P3 later | lacks |  |  |
| GCon | P3 later | lacks |  |  |
| GetDocumentUserText | P3 later | lacks |  |  |
| GetIssueState | P3 later | lacks |  |  |
| GetUserText | P3 later | lacks |  |  |
| GradientView | P3 later | lacks |  |  |
| Grasshopper | P3 later | partial |  | own node editor (Nodes button) |
| GrasshopperDeveloperSettings | P3 later | lacks |  |  |
| GrasshopperFolders | P3 later | lacks |  |  |
| GrasshopperGetSDKDocumentation | P3 later | lacks |  |  |
| GrasshopperIgnorePlugin | P3 later | lacks |  |  |
| GrasshopperLoadOneByOne | P3 later | lacks |  |  |
| GrasshopperPlayer | P3 later | lacks |  |  |
| GrasshopperPluginList | P3 later | lacks |  |  |
| Grid | P3 later | lacks |  |  |
| GroundPlane | P3 later | lacks |  |  |
| Group | P3 later | lacks |  |  |
| Gumball | P3 later | partial |  | gumball move/rotate only |
| GumballAlignment | P3 later | lacks |  |  |
| GumballAutoReset | P3 later | lacks |  |  |
| GumballDynamicRelocate | P3 later | lacks |  |  |
| GumballRelocate | P3 later | lacks |  |  |
| GumballReset | P3 later | lacks |  |  |
| GumballScaleMode | P3 later | lacks |  |  |
| GumballSettings | P3 later | lacks |  |  |
| HandleCurve | P3 later | lacks |  |  |
| HatchBase | P3 later | lacks |  |  |
| HatchScale | P3 later | lacks |  |  |
| HBar | P3 later | lacks |  |  |
| Help | P3 later | lacks |  |  |
| Hide | P3 later | lacks |  |  |
| HideInDetail | P3 later | lacks |  |  |
| HideLayersInDetail | P3 later | lacks |  |  |
| HidePt | P3 later | lacks |  |  |
| HideRenderMesh | P3 later | lacks |  |  |
| HideSwap | P3 later | lacks |  |  |
| HighlightObjectLayers | P3 later | lacks |  |  |
| History | P3 later | lacks |  |  |
| HistoryPurge | P3 later | lacks |  |  |
| HistoryUpdate | P3 later | lacks |  |  |
| Hydrostatics | P3 later | lacks |  |  |
| Hyperlink | P3 later | lacks |  |  |
| IgesImportOptions | P3 later | lacks |  |  |
| IGESStudy | P3 later | lacks |  |  |
| Import | P3 later | partial |  | File > Import |
| ImportAnnotationStyles | P3 later | lacks |  |  |
| ImportLayout | P3 later | lacks |  |  |
| IncrementalSave | P3 later | lacks |  |  |
| InfinitePlane | P3 later | lacks |  |  |
| Insert | P3 later | lacks |  |  |
| InsertControlPoint | P3 later | lacks |  |  |
| InsertEditPoint | P3 later | lacks |  |  |
| InsertKink | P3 later | lacks |  |  |
| InsertLineIntoCrv | P3 later | lacks |  |  |
| InsertPoint | P3 later | lacks |  |  |
| Inset | P3 later | lacks |  |  |
| IntersectSelf | P3 later | lacks |  |  |
| Invert | P3 later | lacks |  |  |
| InvertPt | P3 later | lacks |  |  |
| Isolate | P3 later | lacks |  |  |
| IsolateLock | P3 later | lacks |  |  |
| Isometric | P3 later | lacks |  |  |
| JoinCopy | P3 later | lacks |  |  |
| Lasso | P3 later | lacks |  |  |
| Layer | P3 later | has | automated test |  |
| LayerBook | P3 later | lacks |  |  |
| LayerStateManager | P3 later | lacks |  |  |
| Layout | P3 later | lacks |  |  |
| LayoutProperties | P3 later | lacks |  |  |
| Layouts | P3 later | lacks |  |  |
| Libraries | P3 later | lacks |  |  |
| Lights | P3 later | lacks |  |  |
| LimitReferenceModel | P3 later | lacks |  |  |
| LinearLight | P3 later | lacks |  |  |
| LineThroughPt | P3 later | lacks |  |  |
| LinetypeDisplay | P3 later | lacks |  |  |
| Linetypes | P3 later | lacks |  |  |
| List | P3 later | lacks |  |  |
| LoadScript | P3 later | lacks |  |  |
| Lock | P3 later | lacks |  |  |
| LockSwap | P3 later | lacks |  |  |
| LockViewport | P3 later | lacks |  |  |
| Login | P3 later | lacks |  |  |
| Logout | P3 later | lacks |  |  |
| MacroEditor | P3 later | lacks |  |  |
| Macros | P3 later | lacks |  |  |
| Maelstrom | P3 later | lacks |  |  |
| MakeHole | P3 later | lacks |  |  |
| MakeSubDFriendly | P3 later | lacks |  |  |
| MakeUniform | P3 later | lacks |  |  |
| MakeUniformUV | P3 later | lacks |  |  |
| MappingWidget | P3 later | lacks |  |  |
| MappingWidgetOff | P3 later | lacks |  |  |
| MarkFoci | P3 later | lacks |  |  |
| Match | P3 later | lacks |  |  |
| MatchAnnotation | P3 later | lacks |  |  |
| MatchLayer | P3 later | lacks |  |  |
| MatchMapping | P3 later | lacks |  |  |
| MatchMeshEdge | P3 later | lacks |  |  |
| MatchProperties | P3 later | lacks |  |  |
| Materials | P3 later | has | not yet tried |  |
| Maximize | P3 later | lacks |  |  |
| MaxViewport | P3 later | lacks |  |  |
| Menus | P3 later | lacks |  |  |
| Merge2MeshFaces | P3 later | lacks |  |  |
| MergeAllCoplanarFaces | P3 later | lacks |  |  |
| MergeCoplanarFace | P3 later | lacks |  |  |
| MergeCrv | P3 later | lacks |  |  |
| MergeFaces | P3 later | lacks |  |  |
| Mesh | P3 later | lacks |  |  |
| MeshBooleanDifference | P3 later | lacks |  |  |
| MeshBooleanIntersection | P3 later | lacks |  |  |
| MeshBooleanSplit | P3 later | lacks |  |  |
| MeshBooleanUnion | P3 later | lacks |  |  |
| MeshBox | P3 later | lacks |  |  |
| MeshCone | P3 later | lacks |  |  |
| MeshCylinder | P3 later | lacks |  |  |
| MeshEllipsoid | P3 later | lacks |  |  |
| MeshFromLines | P3 later | lacks |  |  |
| MeshFromPoints | P3 later | lacks |  |  |
| MeshIntersect | P3 later | lacks |  |  |
| MeshOutline | P3 later | lacks |  |  |
| MeshPatch | P3 later | lacks |  |  |
| MeshPlane | P3 later | lacks |  |  |
| MeshPolyline | P3 later | lacks |  |  |
| MeshRepair | P3 later | lacks |  |  |
| MeshSelfIntersect | P3 later | lacks |  |  |
| MeshSphere | P3 later | lacks |  |  |
| MeshSplit | P3 later | lacks |  |  |
| MeshToNURB | P3 later | lacks |  |  |
| MeshTorus | P3 later | lacks |  |  |
| MeshTrim | P3 later | lacks |  |  |
| MeshTruncatedCone | P3 later | lacks |  |  |
| MigratePlugins | P3 later | lacks |  |  |
| Minimize | P3 later | lacks |  |  |
| MirrorHole | P3 later | lacks |  |  |
| ModelBasepoint | P3 later | lacks |  |  |
| ModifyRadius | P3 later | lacks |  |  |
| MoveCrv | P3 later | lacks |  |  |
| MoveEdge | P3 later | lacks |  |  |
| MoveExtractedIsocurve | P3 later | lacks |  |  |
| MoveHole | P3 later | lacks |  |  |
| MoveTargetToObjects | P3 later | lacks |  |  |
| MoveUntrimmedEdge | P3 later | lacks |  |  |
| MoveUntrimmedFace | P3 later | lacks |  |  |
| MoveUVN | P3 later | lacks |  |  |
| MPlane | P3 later | lacks |  |  |
| MultiPause | P3 later | lacks |  |  |
| NamedCPlane | P3 later | partial |  | CPlane presets only |
| NamedPosition | P3 later | lacks |  |  |
| NamedSelections | P3 later | lacks |  |  |
| NamedView | P3 later | lacks |  |  |
| NestedClippingDrawing | P3 later | lacks |  |  |
| New | P3 later | partial |  | File > New |
| NewFloatingViewport | P3 later | lacks |  |  |
| NewViewport | P3 later | lacks |  |  |
| NextOrthoViewport | P3 later | lacks |  |  |
| NextPerspectiveViewport | P3 later | lacks |  |  |
| NextU | P3 later | lacks |  |  |
| NextV | P3 later | lacks |  |  |
| NextViewport | P3 later | lacks |  |  |
| NextViewportToTop | P3 later | lacks |  |  |
| NoEcho | P3 later | lacks |  |  |
| NonmanifoldMerge | P3 later | lacks |  |  |
| Notes | P3 later | lacks |  |  |
| Notifications | P3 later | lacks |  |  |
| OffsetMesh | P3 later | lacks |  |  |
| OffsetMultiple | P3 later | lacks |  |  |
| OffsetNormal | P3 later | lacks |  |  |
| OffsetSubD | P3 later | lacks |  |  |
| OneLayerOff | P3 later | lacks |  |  |
| OneLayerOn | P3 later | lacks |  |  |
| OneView | P3 later | partial |  | One view button |
| Open | P3 later | partial |  | File > Open |
| OpenURL | P3 later | lacks |  |  |
| Options | P3 later | lacks |  |  |
| OptionsExport | P3 later | lacks |  |  |
| OptionsImport | P3 later | lacks |  |  |
| OptionsPage | P3 later | lacks |  |  |
| OrientCameraToSrf | P3 later | lacks |  |  |
| OrientCrvToEdge | P3 later | lacks |  |  |
| OrientOnCrv | P3 later | lacks |  |  |
| Ortho | P3 later | lacks |  |  |
| OrthoAngle | P3 later | lacks |  |  |
| OrthoSnapToCPlaneZ | P3 later | lacks |  |  |
| Osnap | P3 later | lacks |  |  |
| PackageManager | P3 later | lacks |  |  |
| PackSubDFaces | P3 later | lacks |  |  |
| PackTextures | P3 later | lacks |  |  |
| Pan | P3 later | lacks |  |  |
| Parabola3Pt | P3 later | lacks |  |  |
| Paraboloid | P3 later | lacks |  |  |
| Paste | P3 later | lacks |  |  |
| PatchSingleFace | P3 later | lacks |  |  |
| Pause | P3 later | lacks |  |  |
| PerspectiveAngle | P3 later | lacks |  |  |
| PerspectiveMatch | P3 later | lacks |  |  |
| Picture | P3 later | lacks |  |  |
| PlaceHole | P3 later | lacks |  |  |
| Plan | P3 later | lacks |  |  |
| Planar | P3 later | lacks |  |  |
| PlanarDifference | P3 later | lacks |  |  |
| PlanarIntersection | P3 later | lacks |  |  |
| PlanarMesh | P3 later | lacks |  |  |
| PlanarUnion | P3 later | lacks |  |  |
| PlaneThroughPt | P3 later | lacks |  |  |
| PlayAnimation | P3 later | lacks |  |  |
| PlugInManager | P3 later | lacks |  |  |
| PointCloud | P3 later | lacks |  |  |
| PointCloudContour | P3 later | lacks |  |  |
| PointCloudSection | P3 later | lacks |  |  |
| PointDeviation | P3 later | lacks |  |  |
| PointGrid | P3 later | lacks |  |  |
| PointLight | P3 later | lacks |  |  |
| PointsFromUV | P3 later | lacks |  |  |
| PointsOff | P3 later | has | not yet tried |  |
| PointsOn | P3 later | has | tested in app by hand |  |
| PolygonCount | P3 later | lacks |  |  |
| PolylineOnMesh | P3 later | lacks |  |  |
| PopupMenu | P3 later | lacks |  |  |
| PopupPopular | P3 later | lacks |  |  |
| PopupToolbar | P3 later | lacks |  |  |
| PrevU | P3 later | lacks |  |  |
| PrevV | P3 later | lacks |  |  |
| PrevViewport | P3 later | lacks |  |  |
| Print | P3 later | lacks |  |  |
| PrintDisplay | P3 later | lacks |  |  |
| ProjectOsnap | P3 later | lacks |  |  |
| Properties | P3 later | partial |  | Properties panel |
| PropertiesPage | P3 later | lacks |  |  |
| PtOffSelected | P3 later | lacks |  |  |
| Purge | P3 later | lacks |  |  |
| PurgeRefObjects | P3 later | lacks |  |  |
| PushPull | P3 later | lacks |  |  |
| PushViewportToBack | P3 later | lacks |  |  |
| QuadrangulateMesh | P3 later | lacks |  |  |
| QuadRemesh | P3 later | lacks |  |  |
| Radiate | P3 later | lacks |  |  |
| RadiateFind | P3 later | lacks |  |  |
| Radius | P3 later | lacks |  |  |
| ReadCommandFile | P3 later | lacks |  |  |
| ReadEveryIGESEntity | P3 later | lacks |  |  |
| ReadViewportsFromFile | P3 later | lacks |  |  |
| RebuildCrvNonUniform | P3 later | lacks |  |  |
| RebuildMesh | P3 later | lacks |  |  |
| RebuildMeshNormals | P3 later | lacks |  |  |
| RecordAnimation | P3 later | lacks |  |  |
| RectangularLight | P3 later | lacks |  |  |
| Redo | P3 later | has | not yet tried |  |
| RedoMultiple | P3 later | lacks |  |  |
| RedoView | P3 later | lacks |  |  |
| ReduceMesh | P3 later | lacks |  |  |
| ReducePointCloud | P3 later | lacks |  |  |
| ReducePolyline | P3 later | lacks |  |  |
| Reflect | P3 later | lacks |  |  |
| RefreshAllTextures | P3 later | lacks |  |  |
| RefreshShade | P3 later | lacks |  |  |
| ReleaseFromCage | P3 later | lacks |  |  |
| RemapCPlane | P3 later | lacks |  |  |
| RememberCopyOptions | P3 later | lacks |  |  |
| RemoveAllNakedMicroEdges | P3 later | lacks |  |  |
| RemoveControlPoint | P3 later | lacks |  |  |
| RemoveCrease | P3 later | lacks |  |  |
| RemoveFromGroup | P3 later | lacks |  |  |
| RemoveGuide | P3 later | lacks |  |  |
| RemoveMappingChannel | P3 later | lacks |  |  |
| RemoveMultiKnot | P3 later | lacks |  |  |
| RemovePerFaceColors | P3 later | lacks |  |  |
| RemoveSymmetry | P3 later | lacks |  |  |
| Render | P3 later | lacks |  |  |
| RenderArctic | P3 later | lacks |  |  |
| RenderAssignMaterialToLayer | P3 later | lacks |  |  |
| RenderAssignMaterialToLayersOfObjects | P3 later | lacks |  |  |
| RenderAssignMaterialToObjects | P3 later | lacks |  |  |
| RenderBlowup | P3 later | lacks |  |  |
| Rendering | P3 later | lacks |  |  |
| RenderInWindow | P3 later | lacks |  |  |
| RenderMergeIdenticalMaterials | P3 later | lacks |  |  |
| RenderOpenLastRendering | P3 later | lacks |  |  |
| RenderOpenRenderImage | P3 later | lacks |  |  |
| RenderPreview | P3 later | lacks |  |  |
| RenderPreviewInWindow | P3 later | lacks |  |  |
| RenderPreviewWindow | P3 later | lacks |  |  |
| RenderReportImageFiles | P3 later | lacks |  |  |
| RenderReportMissingImageFiles | P3 later | lacks |  |  |
| RenderWindow | P3 later | lacks |  |  |
| RepairSubD | P3 later | lacks |  |  |
| Repeat | P3 later | lacks |  |  |
| ReplaceBlock | P3 later | lacks |  |  |
| Rescue3dmFile | P3 later | lacks |  |  |
| RescueBlockOrphans | P3 later | lacks |  |  |
| Reset | P3 later | lacks |  |  |
| ResetMessageBoxes | P3 later | lacks |  |  |
| Restore | P3 later | lacks |  |  |
| RevCloud | P3 later | lacks |  |  |
| Revert | P3 later | lacks |  |  |
| RevolvedHole | P3 later | lacks |  |  |
| Rib | P3 later | lacks |  |  |
| RibbonOffset | P3 later | lacks |  |  |
| RLeaderEdit | P3 later | lacks |  |  |
| RotateCamera | P3 later | lacks |  |  |
| RotateHole | P3 later | lacks |  |  |
| RotateView | P3 later | lacks |  |  |
| RoundHole | P3 later | lacks |  |  |
| RTextEdit | P3 later | lacks |  |  |
| Run | P3 later | lacks |  |  |
| RunPythonScript | P3 later | lacks |  |  |
| RunScript | P3 later | lacks |  |  |
| Save | P3 later | partial |  | File > Save |
| SaveACopy | P3 later | lacks |  |  |
| SaveAs | P3 later | partial |  | File > Save As |
| SaveAsTemplate | P3 later | lacks |  |  |
| SaveClippingSectionCPlanes | P3 later | lacks |  |  |
| SaveClippingSectionViews | P3 later | lacks |  |  |
| SaveRenderWindowAs | P3 later | lacks |  |  |
| SaveSmall | P3 later | lacks |  |  |
| SaveWindowLayout | P3 later | lacks |  |  |
| ScaleByPlane | P3 later | lacks |  |  |
| ScalePositions | P3 later | lacks |  |  |
| ScaleTextHeight | P3 later | lacks |  |  |
| ScreenCaptureToClipboard | P3 later | lacks |  |  |
| ScreenCaptureToFile | P3 later | lacks |  |  |
| ScriptEditor | P3 later | lacks |  |  |
| SelAll | P3 later | has | not yet tried |  |
| SelAnnotationStyle | P3 later | lacks |  |  |
| SelBadObjects | P3 later | lacks |  |  |
| SelBlockInstance | P3 later | lacks |  |  |
| SelBlockInstanceNamed | P3 later | lacks |  |  |
| SelBoundary | P3 later | lacks |  |  |
| SelBox | P3 later | lacks |  |  |
| SelBrush | P3 later | lacks |  |  |
| SelBrushPoints | P3 later | lacks |  |  |
| SelCaptives | P3 later | lacks |  |  |
| SelChain | P3 later | lacks |  |  |
| SelChildren | P3 later | lacks |  |  |
| SelCircular | P3 later | lacks |  |  |
| SelClippingPlane | P3 later | lacks |  |  |
| SelClippingPlaneInViewport | P3 later | lacks |  |  |
| SelClosedCrv | P3 later | lacks |  |  |
| SelClosedMesh | P3 later | lacks |  |  |
| SelClosedPolysrf | P3 later | lacks |  |  |
| SelClosedSrf | P3 later | lacks |  |  |
| SelClosedSubD | P3 later | lacks |  |  |
| SelColor | P3 later | lacks |  |  |
| SelConnected | P3 later | lacks |  |  |
| SelConnectedMeshFaces | P3 later | lacks |  |  |
| SelControlPoint | P3 later | lacks |  |  |
| SelControlPointRegion | P3 later | lacks |  |  |
| SelControls | P3 later | lacks |  |  |
| SelCrossing | P3 later | lacks |  |  |
| SelCrv | P3 later | lacks |  |  |
| SelDetail | P3 later | lacks |  |  |
| SelDim | P3 later | lacks |  |  |
| SelDimAngular | P3 later | lacks |  |  |
| SelDimCentermark | P3 later | lacks |  |  |
| SelDimLinear | P3 later | lacks |  |  |
| SelDimOrdinate | P3 later | lacks |  |  |
| SelDimOverride | P3 later | lacks |  |  |
| SelDimRadial | P3 later | lacks |  |  |
| SelDimTextOverride | P3 later | lacks |  |  |
| SelDot | P3 later | lacks |  |  |
| SelDup | P3 later | lacks |  |  |
| SelDupAll | P3 later | lacks |  |  |
| Select | P3 later | lacks |  |  |
| SelectionFilter | P3 later | lacks |  |  |
| SelectionFilterEdges | P3 later | lacks |  |  |
| SelectionFilterEnable | P3 later | lacks |  |  |
| SelectionFilterFaces | P3 later | lacks |  |  |
| SelectionFilterNone | P3 later | lacks |  |  |
| SelectionFilterToggle | P3 later | lacks |  |  |
| SelectionFilterVertices | P3 later | lacks |  |  |
| SelEdgeLoop | P3 later | lacks |  |  |
| SelEdgeRing | P3 later | lacks |  |  |
| SelExtrusion | P3 later | lacks |  |  |
| SelFaceLoop | P3 later | lacks |  |  |
| SelFacesToBoundary | P3 later | lacks |  |  |
| SelFence | P3 later | lacks |  |  |
| SelFontUse | P3 later | lacks |  |  |
| SelGroup | P3 later | lacks |  |  |
| SelHatch | P3 later | lacks |  |  |
| SelID | P3 later | lacks |  |  |
| SelKey | P3 later | lacks |  |  |
| SelKeyValue | P3 later | lacks |  |  |
| SelLast | P3 later | lacks |  |  |
| SelLayer | P3 later | lacks |  |  |
| SelLayerNumber | P3 later | lacks |  |  |
| SelLeader | P3 later | lacks |  |  |
| SelLight | P3 later | lacks |  |  |
| SelLine | P3 later | lacks |  |  |
| SelLinetype | P3 later | lacks |  |  |
| SelMappingWidget | P3 later | lacks |  |  |
| SelMaterialName | P3 later | lacks |  |  |
| SelMesh | P3 later | lacks |  |  |
| SelMeshEdges | P3 later | lacks |  |  |
| SelMeshFacesByArea | P3 later | lacks |  |  |
| SelMeshFacesByAspectRatio | P3 later | lacks |  |  |
| SelMeshFacesByDraftAngle | P3 later | lacks |  |  |
| SelMeshFacesByEdgeLength | P3 later | lacks |  |  |
| SelMeshPart | P3 later | lacks |  |  |
| SelMirroredBlocks | P3 later | lacks |  |  |
| SelNakedMeshEdgePt | P3 later | lacks |  |  |
| SelName | P3 later | lacks |  |  |
| SelNamedViewWidget | P3 later | lacks |  |  |
| SelNone | P3 later | has | not yet tried |  |
| SelNonManifold | P3 later | lacks |  |  |
| SelObjectsWithHistory | P3 later | lacks |  |  |
| SelOpenCrv | P3 later | lacks |  |  |
| SelOpenMesh | P3 later | lacks |  |  |
| SelOpenPolysrf | P3 later | lacks |  |  |
| SelOpenSrf | P3 later | lacks |  |  |
| SelOpenSubD | P3 later | lacks |  |  |
| SelParents | P3 later | lacks |  |  |
| SelPicture | P3 later | lacks |  |  |
| SelPlanarCrv | P3 later | lacks |  |  |
| SelPlanarSrf | P3 later | lacks |  |  |
| SelPolyline | P3 later | lacks |  |  |
| SelPolysrf | P3 later | lacks |  |  |
| SelPrev | P3 later | lacks |  |  |
| SelPt | P3 later | lacks |  |  |
| SelPtCloud | P3 later | lacks |  |  |
| SelRectangular | P3 later | lacks |  |  |
| SelRenderColor | P3 later | lacks |  |  |
| SelSelfIntersectingCrv | P3 later | lacks |  |  |
| SelShortCrv | P3 later | lacks |  |  |
| SelSmall | P3 later | lacks |  |  |
| SelSrf | P3 later | lacks |  |  |
| SelSubD | P3 later | lacks |  |  |
| SelSubDEdges | P3 later | lacks |  |  |
| SelSubDFriendlyCrv | P3 later | lacks |  |  |
| SelText | P3 later | lacks |  |  |
| SelTrimmedSrf | P3 later | lacks |  |  |
| SelU | P3 later | lacks |  |  |
| SelUntrimmedSrf | P3 later | lacks |  |  |
| SelUV | P3 later | lacks |  |  |
| SelV | P3 later | lacks |  |  |
| SelValue | P3 later | lacks |  |  |
| SelVisible | P3 later | lacks |  |  |
| SelVolumeObject | P3 later | lacks |  |  |
| SelVolumePipe | P3 later | lacks |  |  |
| SelVolumeSphere | P3 later | lacks |  |  |
| SelWindow | P3 later | lacks |  |  |
| SendBackward | P3 later | lacks |  |  |
| SendToBack | P3 later | lacks |  |  |
| SetActiveViewport | P3 later | lacks |  |  |
| SetCurrentAnnotationStyle | P3 later | lacks |  |  |
| SetCurrentRenderPlugIn | P3 later | lacks |  |  |
| SetCustomLinetype | P3 later | lacks |  |  |
| SetDimensionLayer | P3 later | lacks |  |  |
| SetDisplayMode | P3 later | has | tested in app by hand |  |
| SetDocumentUserText | P3 later | lacks |  |  |
| SetFlythroughAnimation | P3 later | lacks |  |  |
| SetGroupName | P3 later | lacks |  |  |
| SetIgesLayerLevelMap | P3 later | lacks |  |  |
| SetLayerLinetype | P3 later | lacks |  |  |
| SetLayerToObject | P3 later | lacks |  |  |
| SetLinetype | P3 later | lacks |  |  |
| SetLinetypeScale | P3 later | lacks |  |  |
| SetMaximizedViewport | P3 later | lacks |  |  |
| SetMeshSurfaceParameters | P3 later | lacks |  |  |
| SetObjectDisplayMode | P3 later | lacks |  |  |
| SetObjectName | P3 later | lacks |  |  |
| SetOneDaySunAnimation | P3 later | lacks |  |  |
| SetOrtho | P3 later | lacks |  |  |
| SetPathAnimation | P3 later | lacks |  |  |
| SetPerFaceColorByFacePack | P3 later | lacks |  |  |
| SetPlanar | P3 later | lacks |  |  |
| SetPt | P3 later | lacks |  |  |
| SetRedrawOff | P3 later | lacks |  |  |
| SetRedrawOn | P3 later | lacks |  |  |
| SetSeasonalSunAnimation | P3 later | lacks |  |  |
| SetSnap | P3 later | lacks |  |  |
| SetSpotlightToView | P3 later | lacks |  |  |
| SetTurntableAnimation | P3 later | lacks |  |  |
| SetUserText | P3 later | has | not yet tried |  |
| SetView | P3 later | lacks |  |  |
| SetViewFocusDistance | P3 later | lacks |  |  |
| SetViewToSpotlight | P3 later | lacks |  |  |
| SetWorkingFolder | P3 later | lacks |  |  |
| SetZoomExtentsBorder | P3 later | lacks |  |  |
| Shade | P3 later | lacks |  |  |
| ShadeSelected | P3 later | lacks |  |  |
| Shear | P3 later | lacks |  |  |
| ShortPath | P3 later | lacks |  |  |
| Show | P3 later | lacks |  |  |
| ShowDir | P3 later | lacks |  |  |
| ShowDirOff | P3 later | lacks |  |  |
| ShowEdgesOff | P3 later | has | not yet tried |  |
| ShowEnds | P3 later | lacks |  |  |
| ShowEndsOff | P3 later | lacks |  |  |
| ShowInDetail | P3 later | lacks |  |  |
| ShowLayersInDetail | P3 later | lacks |  |  |
| ShowOsnap | P3 later | lacks |  |  |
| ShowPt | P3 later | lacks |  |  |
| ShowRenderMesh | P3 later | lacks |  |  |
| ShowSelected | P3 later | lacks |  |  |
| Shutline | P3 later | lacks |  |  |
| SimplifyCrv | P3 later | lacks |  |  |
| Sketch | P3 later | lacks |  |  |
| Slab | P3 later | has | automated test |  |
| Smooth | P3 later | lacks |  |  |
| Snap | P3 later | lacks |  |  |
| Snapshots | P3 later | lacks |  |  |
| SnapshotsAdd | P3 later | lacks |  |  |
| SoftEditCrv | P3 later | lacks |  |  |
| SoftEditSrf | P3 later | lacks |  |  |
| SoftMove | P3 later | lacks |  |  |
| SoftTransform | P3 later | lacks |  |  |
| SolidPtOff | P3 later | lacks |  |  |
| SolidPtOn | P3 later | lacks |  |  |
| SplitDisjointMesh | P3 later | lacks |  |  |
| SplitMeshEdge | P3 later | lacks |  |  |
| SplitMeshFaceWithLine | P3 later | lacks |  |  |
| SplitMeshWithCurve | P3 later | lacks |  |  |
| Spotlight | P3 later | lacks |  |  |
| SrfSeam | P3 later | lacks |  |  |
| StartAnimation | P3 later | lacks |  |  |
| Stretch | P3 later | lacks |  |  |
| SubCrv | P3 later | lacks |  |  |
| SubDBox | P3 later | lacks |  |  |
| SubDBridge | P3 later | lacks |  |  |
| SubDCylinder | P3 later | lacks |  |  |
| SubDDisplayToggle | P3 later | lacks |  |  |
| SubDExpand | P3 later | lacks |  |  |
| SubDFromMesh | P3 later | lacks |  |  |
| SubDLoft | P3 later | lacks |  |  |
| SubDSphere | P3 later | lacks |  |  |
| SubDSweep1 | P3 later | lacks |  |  |
| SubDSweep2 | P3 later | lacks |  |  |
| SubDTorus | P3 later | lacks |  |  |
| Sun | P3 later | lacks |  |  |
| Symmetry | P3 later | lacks |  |  |
| TabbedPanels | P3 later | lacks |  |  |
| TCone | P3 later | lacks |  |  |
| TextObject | P3 later | lacks |  |  |
| Thicken | P3 later | lacks |  |  |
| ToggleSubDDisplay | P3 later | lacks |  |  |
| Toolbar | P3 later | lacks |  |  |
| ToolbarLayout | P3 later | lacks |  |  |
| TrueTypeText | P3 later | lacks |  |  |
| Tube | P3 later | lacks |  |  |
| Tween | P3 later | lacks |  |  |
| TweenCurves | P3 later | lacks |  |  |
| TweenCurvesOnSrf | P3 later | lacks |  |  |
| TweenSurfaces | P3 later | lacks |  |  |
| Undo | P3 later | has | not yet tried |  |
| UndoMultiple | P3 later | lacks |  |  |
| UndoView | P3 later | lacks |  |  |
| Ungroup | P3 later | lacks |  |  |
| UnifyMeshNormals | P3 later | lacks |  |  |
| UnifyTrimDir | P3 later | lacks |  |  |
| UnjoinEdge | P3 later | lacks |  |  |
| Unlock | P3 later | lacks |  |  |
| UnlockSelected | P3 later | lacks |  |  |
| UnweldEdge | P3 later | lacks |  |  |
| UnweldVertices | P3 later | lacks |  |  |
| UnwrapMesh | P3 later | lacks |  |  |
| UVEditor | P3 later | lacks |  |  |
| VariableBlendSrf | P3 later | lacks |  |  |
| VariableChamferSrf | P3 later | lacks |  |  |
| VariableFilletSrf | P3 later | lacks |  |  |
| VBar | P3 later | lacks |  |  |
| ViewCaptureToClipboard | P3 later | lacks |  |  |
| ViewCaptureToFile | P3 later | lacks |  |  |
| ViewportProperties | P3 later | lacks |  |  |
| ViewportTitle | P3 later | lacks |  |  |
| VolumeCentroid | P3 later | lacks |  |  |
| VolumeMoments | P3 later | lacks |  |  |
| Walkabout | P3 later | lacks |  |  |
| WeldEdge | P3 later | lacks |  |  |
| WeldVertices | P3 later | lacks |  |  |
| What | P3 later | has | not yet tried |  |
| Wireframe | P3 later | lacks |  |  |
| WorldAxes | P3 later | lacks |  |  |
| ZebraOff | P3 later | has | not yet tried |  |
| Zoom | P3 later | lacks |  |  |
| ZoomExtents | P3 later | lacks |  |  |
| ZoomLens | P3 later | lacks |  |  |
| ZoomSelected | P3 later | lacks |  |  |
| ZoomTarget | P3 later | lacks |  |  |
| ZoomWindow | P3 later | lacks |  |  |
