import re, subprocess, glob, collections
akr = {}
for line in subprocess.run(['/tmp/b-core/bin/akriti-cli','commands'],capture_output=True,text=True).stdout.splitlines():
    m = re.match(r'(\S+)\s+\[([^,\]]+)', line)
    if m: akr[m.group(1)] = m.group(2)
src = open('/home/user/akriti/core/src/builtin_commands.cpp').read()
# aliases: add(r, {"Name", {"A","B"}
aliases = {}
for m in re.finditer(r'\{"([A-Za-z0-9]+)", \{([^}]*)\}', src):
    for a in re.findall(r'"([A-Za-z0-9]+)"', m.group(2)): aliases[a] = m.group(1)
tested = set()
for f in glob.glob('/home/user/akriti/tests/*.cpp'):
    for s in re.findall(r'"([A-Za-z0-9]+)[ "]', open(f).read()):
        if s in akr: tested.add(s)
hand = {'BlendSrf','Sweep2','Trim','ExtractSrf','Intersect','ExtrudeCrvToPoint','PointsOn','Zebra','SetDisplayMode','Fin','CurvatureGraph','UnrollSrf','MatchSrf','Heightfield','DraftAngleAnalysis','ShowEdges'}            # picked with the mouse in the running app
inapp = {'Sweep2','EdgeSrf','Patch','NetworkSrf','ExtrudeCrvToPoint','ExtrudeCrvTapered','Trim','Contour','RailRevolve',
         'SrfPt','Untrim','Split','ShrinkTrimmedSrf','Flip','ExtendSrf','Rebuild','ExtractIsocurve','DupEdge','DupBorder','Plane','Circle','Line','InterpCrv','Arc','Rectangle','Sphere'}
names = []
for fn in ['/tmp/rhino_a_sh.txt','/tmp/rhino_sh_z.txt']:
    for n in re.split(r'[,\n]', open(fn).read()):
        n = n.strip()
        if n and re.match(r'^[A-Za-z0-9]+$', n) and n not in names: names.append(n)
drop = {'Slash','ShowSwap','TestMakeObjectsUnique','SubDVertexTypeCorner','TrimByLayer','Truncate'}
names = [n for n in names if n not in drop]
partial = {'EMap':'EMap (all views)','Fillet':'FilletCrv (curves only)','Chamfer':'ChamferEdge (solid edges only)','Array':'ArrayLinear',
 'ExtrudeCrvAlongCrv':'ExtrudeAlong','Sweep1':'Sweep1 (no options yet)','Text':'Text (no fonts or frames)',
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
MergeSrf ChangeDegree InsertKnot RemoveKnot InsertEdge Fin Ribbon Heightfield FitSrf FlattenSrf FlowAlongSrf DevLoft
ExtractSrf ExtractIsocurve Isocurve Join Explode Cap CurvatureAnalysis DraftAngleAnalysis EMap Zebra EdgeContinuity
ShowEdges JoinEdge SplitEdge MergeEdge MergeAllEdges Unroll UnrollSrf Smash Squish SplitFace Pipe MultiPipe Bridge Drape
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
rows = []; cnt = collections.Counter(); pc = collections.Counter()
for n in sorted(names, key=lambda x: (prio(x), x.lower())):
    a = n if n in akr else aliases.get(n)
    if a:
        st = 'has'
        how = 'tested in app by hand' if a in hand else ('run in the app' if a in inapp else ('automated test' if a in tested else 'not yet tried'))
        note = '' if a == n else 'as ' + a
    elif n in partial:
        st, how, note = 'partial', '', partial[n]
    else:
        st, how, note = 'lacks', '', ''
    cnt[st]+=1; pc[(prio(n),st)]+=1
    rows.append((n, prio(n), st, how, note))
out = ['# Rhino command parity','',
'Build order for matching Rhino. Names come from McNeel\'s public Rhino 8 command reference (A to ShowRenderMesh read from the page; the rest of S to Z written from memory and still to be checked against that page). Nothing here comes from Rhino\'s code, help text or icons.','',
'Status: **has** means Akriti has a command of that name (or a Rhino alias). **partial** means a related Akriti command covers part of it. **lacks** means nothing yet. The last column says how the Akriti command was checked: by hand with the mouse in the running app, run in the app from its command line, by an automated test, or not yet tried. A "has" is not a claim that every Rhino option is there.','',
f'Totals: {len(rows)} Rhino commands listed. has {cnt["has"]}, partial {cnt["partial"]}, lacks {cnt["lacks"]}.','',
'| Priority | has | partial | lacks |','|---|---|---|---|']
for p in ['P1 surfaces','P2 modelling','P3 later']:
    out.append(f'| {p} | {pc[(p,"has")]} | {pc[(p,"partial")]} | {pc[(p,"lacks")]} |')
out += ['','| Rhino command | Priority | Status | Checked | Note |','|---|---|---|---|---|']
for r in rows: out.append('| ' + ' | '.join(r) + ' |')
open('/home/user/akriti/docs/parity/RHINO_COMMANDS.md','w').write('\n'.join(out)+'\n')
print(len(rows), cnt, dict(pc))
