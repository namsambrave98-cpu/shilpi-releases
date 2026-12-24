import re, subprocess, glob, collections, os, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
akr = {}
for line in subprocess.run([sys.argv[1],'commands'],capture_output=True,text=True).stdout.splitlines():
    m = re.match(r'(\S+)\s+\[([^,\]]+)', line)
    if m: akr[m.group(1)] = m.group(2)
# Commands of the window itself (views, panels, files) are listed in the app's keymap.
app = open(root+'/app/src/keymap.cpp').read()
app = app[app.index('App::appCommands()'):app.index('App::findAppCommand')]
for n in re.findall(r'\n      \{"([A-Za-z0-9]+)"', app): akr.setdefault(n, 'App'); 
for n in re.findall(r'\{"(Grasshopper[A-Za-z]*)",', open(root+'/app/src/gh_panel.cpp').read()): akr.setdefault(n, 'App')
inwindow = set(re.findall(r'\n      \{"([A-Za-z0-9]+)"', app))
aliases = {}
for line in subprocess.run([sys.argv[1],'commands','table'],capture_output=True,text=True).stdout.splitlines():
    f = line.split('\t')
    for a in f[1].split(', '):
        if a: aliases[a] = f[0]
tested = set()
for f in glob.glob(root+'/tests/*.cpp'):
    for s in re.findall(r'"([A-Za-z0-9]+)[ "]', open(f).read()):
        if s in akr: tested.add(s)
hand = {'DeleteMeshFaces','ExtractMeshFaces','Mesh','MeshBox','MeshSphere','ApplyBoxMapping','ApplyCylindricalMapping','MappingWidget','MappingWidgetOff','Unwrap','UVEditor','RenderAssignMaterialToObjects','RenderAssignMaterialToLayer','Libraries','Group','BlendSrf','Sweep2','Trim','ExtractSrf','Intersect','ExtrudeCrvToPoint','PointsOn','Zebra','SetDisplayMode','Fin','CurvatureGraph','UnrollSrf','MatchSrf','Heightfield','DraftAngleAnalysis','ShowEdges','SplitFace','Hide','Show','ShowSelected','Lock','Unlock','RoundHole','MoveHole','UndoView','ShowDir','ClippingPlane','History'}            # picked with the mouse in the running app
inapp = {'Sweep2','EdgeSrf','Patch','NetworkSrf','ExtrudeCrvToPoint','ExtrudeCrvTapered','Trim','Contour','RailRevolve',
         'SrfPt','Untrim','Split','ShrinkTrimmedSrf','Flip','ExtendSrf','Rebuild','ExtractIsocurve','DupEdge','DupBorder','Plane','Circle','Line','InterpCrv','Arc','Rectangle','Sphere',
  'Cap','Explode','ExtrudeAlong','IntersectTwoSets','Join','OffsetSrf','Pipe','PlanarSrf','ProjectToCPlane','Revolve','Section','Sweep1',
  'ArrayLinear','ArrayPolar','BooleanIntersection','BoundingBox','ChamferEdge','Cone','Copy','Distance','Ellipse','FilletCrv','FilletEdge',
  'Length','Make2D','Mirror','Offset','Polygon','Scale1D','Shell','Torus','ChangeLayer','Delete','Materials','Redo','SelAll','SelNone',
  'SetUserText','Undo','What','EMap','EMapOff','ZebraOff','PointsOff','CurvatureGraphOff','ShowEdgesOff','DraftAngleAnalysisOff','ExtrudeCrvAlongCrv',
  'Drape','SrfControlPtGrid','ArraySrf','Reparameterize','EdgeContinuity','ApplyCrv','CurveThroughSrfControlPt','ShrinkTrimmedSrfToEdge',
  'SplitEdge','MergeEdge','JoinEdge','FitSrf','OrientOnSrf',
  'Flow','FlowAlongSrf','Twist','Taper','Bend','CurvatureAnalysis','CurvatureAnalysisOff',
  'Silhouette','DevLoft','Squish','Smash','ConnectSrf','FlattenSrf',
  'FilletSrfCrv','FilletSrfToRail','ReplaceEdge',
  'SelCrv','SelPt','SelSrf','SelPolysrf','SelClosedPolysrf','SelOpenPolysrf','SelClosedSrf','SelOpenSrf','SelPlanarSrf','SelTrimmedSrf','SelUntrimmedSrf','SelClosedCrv','SelOpenCrv','SelPlanarCrv','SelLine','SelPolyline','SelVisible','SelShortCrv','SelSmall','SelBox','SelVolumeSphere','SelID','SelColor','SelText','SelDim','SelDimLinear','SelDimAngular','SelDimRadial','SelLeader','SelHatch','SelDup','SelDupAll','SelLayer','SelName','SelKey','SelKeyValue','SelChain','SelBoundary','SelVolumeObject','SelLast','SelPrev','Invert','VolumeCentroid','AreaCentroid','AreaMoments','VolumeMoments','Radius','Diameter','Curvature','ClosestPt','CrvDeviation','EvaluatePt','TruncatedCone','TruncatedPyramid','Tube','Paraboloid','CurveThroughPt','LineThroughPt','PointGrid','PlaneThroughPt','CurveThroughPolyline','ExtractSubCrv','DeleteSubCrv','SubCrv','ExtractPt','Shear','What',
  'ChamferSrf','ChangeDegree','CreateUVCrv','DupFaceBorder','EvaluateUVPt','ExtrudeCrv','ExtrudeSrf','ExtrudeSrfAlongCrv','ExtrudeSrfTapered','ExtrudeSrfToPoint','FilletSrf','FitCurveToSurface','InsertKnot','InterpCrvOnSrf','Loft','MakeNonPeriodic','MakePeriodic','MergeAllEdges','MergeSrf','Project','Pull','RebuildEdges','RebuildUV','RefitTrim','RemoveKnot','Ribbon','SetSurfaceTangent','SrfPtGrid','UntrimAll','Align','Angle','ArcBlend','Area','ArrayCrv','BlendCrv','BlendEdge','Boolean2Objects','BooleanDifference','BooleanSplit','BooleanUnion','Box','Catenary','CloseCrv','Conic','CPlane','CreateSolid','Curve','CurveBoolean','Cylinder','Dim','DimAligned','DimAngle','DimDiameter','DimRadius','Dir','Divide','Ellipsoid','Extend','FitCrv','Hatch','Helix','Hyperbola','Leader','Lines','MatchCrvDir','Move','MoveFace','OffsetCrvOnSrf','Orient','Orient3Pt','Parabola','Point','Points','Polyline','Pyramid','Rotate','Rotate3D','Scale','Scale2D','ScaleNU','Spiral','Text','Volume','Layer','Slab',
  'Group','Ungroup','UngroupAll','AddToGroup','RemoveFromGroup','SetGroupName','SelGroup','MatchProperties','Match','MatchLayer','ChangeToCurrentLayer','CopyToLayer','SetLayerToObject','OneLayerOn','OneLayerOff','DupLayer','SimplifyCrv','Fair','RebuildCrvNonUniform','MakeUniform','ConvertToBeziers','ReducePolyline','OffsetMultiple','PlanarUnion','PlanarDifference','PlanarIntersection',
  'Hide','Show','ShowSelected','HideSwap','Lock','Unlock','UnlockSelected','LockSwap','Isolate','Unisolate','IsolateLock','UnisolateLock',
  'RoundHole','MakeHole','PlaceHole','RevolvedHole','MoveHole','CopyHole','RotateHole','MirrorHole','ArrayHole','ArrayHolePolar','UntrimHoles',
  'Zoom','ZoomNaked','ZoomLens','PerspectiveAngle','Pan','RotateView','RotateCamera','MoveTargetToObjects','SetView','Plan','Isometric','NamedView','UndoView','RedoView','MaxViewport','Maximize','OneView','4View','NextViewport','PrevViewport','SetActiveViewport','SetMaximizedViewport','LockViewport','SynchronizeViews','CopyCPlaneToAll','SynchronizeCPlanes','ToggleLeftSidebar','ToggleRightSidebar','Fullscreen','Grid','Shade','ShowDir','ShowDirOff','ShowEnds','ShowEndsOff','Ortho','SetOrtho','Osnap','DisableOsnap','Snap','SetSnap','SnapSize','SnapToOccluded','Gumball','GumballAlignment','SelectionFilter','SelectionFilterEnable','SelectionFilterToggle','SelectionFilterEdges','SelectionFilterFaces','ViewCaptureToFile','CommandHistory','CommandList','Commands','Help','CommandHelp','Repeat',
  'ClippingPlane','EnableClippingPlane','DisableClippingPlane','ClippingPlaneProperties','ClippingSections',
  'History','HistoryUpdate','HistoryPurge','SelChildren','SelParents'}
names = []
for fn in [root+'/tools/rhino_names_a_sh.txt',root+'/tools/rhino_names_sh_z.txt']:
    for n in re.split(r'[,\n]', open(fn).read()):
        n = n.strip()
        if n and re.match(r'^[A-Za-z0-9]+$', n) and n not in names: names.append(n)
drop = {'Slash','ShowSwap','TestMakeObjectsUnique','SubDVertexTypeCorner','TrimByLayer','Truncate'}
names = [n for n in names if n not in drop]
partial = {'EMap':'EMap (all views)','Fillet':'FilletCrv (curves only)','Chamfer':'ChamferEdge (solid edges only)','Array':'ArrayLinear',
 'ExtrudeCrvAlongCrv':'ExtrudeAlong','Sweep1':'Sweep1','Text':'Text (no fonts or frames)',
 'Make2D':'Make2D (no hidden lines)','Layer':'Layer (no layer panel options)','Section':'Section','Properties':'Properties panel',
 'OffsetSrf':'OffsetSrf (no per-face direction)','Mirror':'Mirror','Scale2D':'Scale (uniform only)',
 'Gumball':'gumball move/rotate only','Intersect':'Section','Grasshopper':'own node editor (Nodes button)',
 'NamedCPlane':'CPlane presets only','Hatch':'Hatch (7 patterns)','ExportPDF':'ExportPDF','Export':'File > Export',
 'Import':'File > Import','Open':'File > Open','Save':'File > Save','SaveAs':'File > Save As','New':'File > New',
 'Undo':'Undo','Redo':'Redo','OneView':'One view button','4View':'four views by default','Point':'Point',
 'PlanarSrf':'PlanarSrf','Plane':'Plane (corner to corner only)','Polygon':'Polygon','Ellipse':'Ellipse',
 'Cone':'Cone','Torus':'Torus'}
surf = set('''BlendSrf EdgeSrf NetworkSrf Patch Sweep1 Sweep2 Loft Revolve RailRevolve ExtrudeCrv ExtrudeCrvAlongCrv ExtrudeCrvTapered
ExtrudeCrvToPoint ExtrudeSrf ExtrudeSrfAlongCrv ExtrudeSrfTapered ExtrudeSrfToPoint PlanarSrf Plane SrfPt Srf3Pt SrfPtGrid
SrfControlPtGrid Trim Split Untrim UntrimAll ShrinkTrimmedSrf ShrinkTrimmedSrfToEdge ExtendSrf Rebuild RebuildUV RebuildEdges
ExtractIsocurve DupEdge DupBorder DupFaceBorder Contour Flip OffsetSrf FilletSrf ChamferSrf FilletSrfCrv FilletSrfToRail MatchSrf
MergeSrf ChangeDegree InsertKnot RemoveKnot Fin Ribbon Heightfield FitSrf FlattenSrf FlowAlongSrf DevLoft
ExtractSrf ExtractIsocurve Isocurve Join Explode Cap CurvatureAnalysis DraftAngleAnalysis EMap Zebra EdgeContinuity
ShowEdges JoinEdge SplitEdge MergeEdge MergeAllEdges Unroll UnrollSrf Smash Squish SplitFace Pipe Drape
NetworkSrf ProjectToCPlane Project Pull InterpCrvOnSrf Silhouette Section Intersect IntersectTwoSets ConnectSrf
EdgeSrf Sweep2 Contour SetSurfaceTangent ReplaceEdge MakePeriodic MakeNonPeriodic Reparameterize RefitTrim
ExtendSrf ArraySrf OrientOnSrf CreateUVCrv ApplyCrv FitCurveToSurface CurveThroughSrfControlPt EvaluateUVPt'''.split())
curves = set('''Line Lines Polyline Curve InterpCrv Arc Circle Ellipse Polygon Rectangle Helix Spiral Offset Fillet Chamfer
BlendCrv Extend Trim Split Join Explode Rebuild FitCrv CloseCrv Point Points Divide Length CurveBoolean OffsetCrvOnSrf
ArcBlend Conic Parabola Hyperbola Catenary MatchCrvDir Dir Intersect'''.split())
solids = set('''Box Sphere Cylinder Cone Torus Pyramid Ellipsoid BooleanUnion BooleanDifference BooleanIntersection BooleanSplit
Boolean2Objects FilletEdge ChamferEdge BlendEdge Shell Cap CreateSolid MoveFace ExtractSrf Volume Area Distance Angle BoundingBox
Move Copy Rotate Rotate3D Scale Scale1D Scale2D ScaleNU Mirror ArrayLinear ArrayPolar Array ArrayCrv Orient Orient3Pt Align
Bend Twist Taper Flow Cage CPlane Make2D Dim DimAligned DimAngle DimRadius DimDiameter Leader Text Hatch Section'''.split())
def prio(n):
    if n in surf: return 'P1 surfaces'
    if n in curves or n in solids: return 'P2 modelling'
    if re.match(r'^(Mesh|SubD|Render|Sel|Show|Hide|Set|Clipping|Dig|Grasshopper|Gumball|Layout|Detail|Named|Print|Rescue|Audit|Point[Cc]loud|Apply|Collapse|Cull|Extract[A-Z]*Mesh|Quad|Reduce|Light|Environment|Material|Texture|EMap|Snapshot)', n): return 'P3 later'
    return 'P3 later'
exec(open(root+'/tools/categories.py').read())
# Main Rhino options each Akriti command still lacks (from trying them in the app on Dec 22).
missing = {'OffsetSrf':'no ThroughPoint, Loose, Tolerance or per-face flip; no direction arrows','Pipe':'one radius only; no start/end radii, Thick, round caps',
 'Revolve':'full turn only by axis points; no start/end angle, Deformable','Section':'vertical planes only',
 'Sweep1':'no seam step, points at the ends, align with a surface, rebuild; Roadlike uses the construction plane only','Loft':'no seam step, tangent match at the ends, split at tangents','ArrayLinear':'no ArrayRect 3D grid',
 'ChamferEdge':'all edges or named edges; no variable distance','FilletEdge':'all edges or named edges; no variable radius, rail type',
 'Make2D':'no hidden lines, silhouettes or layout placement','Mirror':'mirror line on the construction plane only',
 'Offset':'no Through point, corner styles, BothSides, Cap','Polygon':'no Star, edge length or circumscribed options',
 'Scale1D':'construction plane x only, not any direction','Shell':'open faces typed by name, not clicked',
 'Ellipse':'no Diameter, foci, Vertical or around-curve options','Copy':'one copy per run; no InPlace',
 'BoundingBox':'reports the size only; does not make the box','Cone':'no direction constraint','Arc':'three points only; no centre-start-end or tangent options',
 'CurvatureAnalysis':'one colour scale (radius); no Gaussian or mean styles','Bend':'no PreserveStructure',
 'Twist':'no PreserveStructure; turns evenly, without easing in and out','Taper':'no Flat or Infinite options','Flow':'no RigidGroups, Line, Local, TargetSurface or PreserveStructure',
 'FlowAlongSrf':'corners are matched by options, not by where the surfaces are clicked; no Plane or ConstrainNormal','Silhouette':'seen along the construction plane, not the active view',
 'DevLoft':'no ruling editing; may use only part of a rail','FilletSrfCrv':'fixed radius only; no trimming of the surface',
 'FilletSrfToRail':'no trimming or extending of the inputs','RefitTrim':'no Degree, EditKnots or Bezier options','MergeEdge':'merges every edge it can, not one picked edge',
 'ExtrudeAlong':'two points, not along a picked curve',
 'Dir':'flips with an option; no direction arrows drawn yet','Boolean2Objects':'result chosen from a list, not cycled by clicking',
 'CurveBoolean':'no AllRegions option','BlendEdge':'curvature-continuous only where each blend ends on flat faces, else stays round; no variable radius',
 'MoveFace':'along the face normal only','OffsetCrvOnSrf':'one distance; no through-point','ArrayCrv':'number of items only; no spacing by distance',
 'Align':'no Concentric option','CreateSolid':'every enclosed space becomes a solid','Catenary':'depth typed; gravity is the construction plane normal',
 'Helix':'no Vertical or AroundCurve options','Spiral':'no AroundCurve option',
 'SelBoundary':'boundary must be a flat closed curve','SelDup':'matches by size, box and measures','SelBox':'whole object inside an axis-aligned box',
 'Radius':'reports only; no dimension placed','Diameter':'reports only; no dimension placed','CrvDeviation':'reports numbers; no markers drawn',
 'Paraboloid':'by focal length and depth only',
 'MatchProperties':'layer, colour, line style, optionally name and user text; not material yet','Fair':'relaxes control points; no curvature graph shown',
 'MakeUniform':'drops weights on rational curves','DupLayer':'copies one layer, not its sub-layers','Shear':'shears in the construction plane','Join':'no tolerance option','Explode':'no option to explode blocks'}
LACKS = {'AttachGHSData': 'notes for GHS, a ship stability program; of use only with its export', 'NestedClippingDrawing': 'the public pages read so far do not say what it does'}
rows = []; cnt = collections.Counter(); pc = collections.Counter(); gc = collections.Counter()
for n in sorted(names, key=lambda x: (prio(x), x.lower())):
    a = n if n in akr else aliases.get(n)
    if a:
        st = 'has'
        how = 'tested in app by hand' if a in hand else ('run in the app' if a in inapp or a in inwindow else ('automated test' if a in tested else 'not yet tried'))
        note = '' if a == n else 'as ' + a
    elif n in partial:
        st, how, note = 'partial', '', partial[n]
    elif prio(n) == 'P3 later' and category(n) == 'not applicable':
        st, how, note = 'not applicable', '', NOT_APPLICABLE[n]
    else:
        st, how, note = 'lacks', '', ('needs a digitizer arm to build and try it with' if category(n).startswith('hardware') else LACKS.get(n, ''))
    if st == 'has' and a in missing: note = (note + '; ' if note else '') + 'missing: ' + missing[a]
    grp = category(n) if prio(n) == 'P3 later' else prio(n)
    cnt[st]+=1; pc[(prio(n),st)]+=1; gc[(grp,st)]+=1
    rows.append((n, prio(n), grp if prio(n)=='P3 later' else '', st, how, note))
out = ['# Rhino command parity','',
'Build order for matching Rhino. Names come from McNeel\'s public Rhino 8 command reference (A to ShowRenderMesh read from the Rhino 8 list; ShowRenderMesh to Z read from McNeel\'s Rhino 7 and Rhino 6 lists, which the reader tool could fetch whole, plus the commands McNeel\'s "New in Rhino 7" and "New in Rhino 8" pages add in that range. A few late-alphabet commands that Rhino 8 dropped may still be listed). Nothing here comes from Rhino\'s code, help text or icons.','',
'Status: **has** means Akriti has a command of that name (or a Rhino alias). **partial** means a related Akriti command covers part of it. **lacks** means nothing yet. **not applicable** means the command only makes sense inside Rhino itself (its licence, plug-ins, account or website); the note says why, and these are not built. The last column says how the Akriti command was checked: by hand with the mouse in the running app, run in the app from its command line, by an automated test, or not yet tried. A "has" is not a claim that every Rhino option is there.','',
f'Totals: {len(rows)} Rhino commands listed. has {cnt["has"]}, partial {cnt["partial"]}, lacks {cnt["lacks"]}, not applicable {cnt["not applicable"]}.','',
'| Group | has | partial | lacks | not applicable |','|---|---|---|---|---|']
for p in ['P1 surfaces','P2 modelling','everyday work','meshes','SubD','rendering','display and interface','file and settings','hardware (digitizer arms)','not applicable']:
    out.append(f'| {p} | {gc[(p,"has")]} | {gc[(p,"partial")]} | {gc[(p,"lacks")]} | {gc[(p,"not applicable")]} |')
out += ['','| Rhino command | Priority | Group | Status | Checked | Note |','|---|---|---|---|---|---|']
for r in rows: out.append('| ' + ' | '.join(r) + ' |')
open(root+'/docs/parity/RHINO_COMMANDS.md','w').write('\n'.join(out)+'\n')
print(len(rows), cnt); [print(k, gc[(k,'has')], gc[(k,'partial')], gc[(k,'lacks')], gc[(k,'not applicable')]) for k in sorted(set(g for g,_ in gc))]
