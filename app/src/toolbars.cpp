// The toolbars themselves and how a user's changes are kept (toolbars.hpp).
//
// To add a tool: put its command on a toolbar or in a flyout below. Labels and tooltips come from the
// command's own help, icons from icons3d.cpp.
#include "toolbars.hpp"

#include "ribbon.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

namespace ak::app {

namespace {

struct ToolButton {
  const char* left;
  const char* right = nullptr;
};
struct ToolTab {
  const char* name;
  std::vector<ToolButton> tools;
};

const std::vector<ToolTab>& modelTabs() {
  static const std::vector<ToolTab> t = {
      {"Standard",
       {{"New"}, {"Open", "Import"}, {"Save", "SaveAs"}, {"Print"}, {"Export"}, {"|"}, {"Cut"}, {"CopyToClipboard"}, {"Paste"},
        {"Undo", "Redo"}, {"|"}, {"Pan"}, {"RotateView"}, {"Zoom Window", "Zoom Target"}, {"Zoom Extents", "Zoom All"},
        {"Zoom Selected"}, {"UndoView", "RedoView"}, {"4View", "MaxViewport"}, {"SetView Right", "SetView Perspective"},
        {"NamedView"}, {"CPlaneOrigin", "CPlane View"}, {"|"}, {"SelAll", "SelNone"}, {"Hide", "Show"}, {"Lock", "Unlock"},
        {"Layer"}, {"Properties"}, {"|"}, {"MakeBimElement", "BimUpdate"}, {"|"}, {"SetDisplayMode Wireframe"}, {"SetDisplayMode Shaded"}, {"SetDisplayMode Rendered"},
        {"SetDisplayMode Ghosted"}, {"|"}, {"PointsOn", "PointsOff"}, {"Dim"}, {"Distance"}, {"Gumball"}, {"Grasshopper"},
        {"Help"}}},
      {"CPlanes",
       {{"CPlaneOrigin"}, {"CPlaneElevation"}, {"CPlaneObject"}, {"CPlane3Pt"}, {"CPlane View"}, {"CPlane"}, {"|"},
        {"CopyCPlaneToAll"}, {"Plan"}, {"|"}, {"Grid"}, {"SnapSize", "Snap"}}},
      {"Set View",
       {{"Pan"}, {"RotateView"}, {"Zoom Window"}, {"Zoom Extents"}, {"Zoom Selected"}, {"UndoView", "RedoView"}, {"|"},
        {"SetView Top"}, {"SetView Bottom"}, {"SetView Front"}, {"SetView Back"}, {"SetView Left"}, {"SetView Right"},
        {"SetView Perspective"}, {"Isometric"}, {"Plan"}, {"|"}, {"Parallel", "Perspective"}, {"ZoomLens"}, {"Camera"},
        {"NamedView"}, {"MoveTargetToObjects"}, {"|"}, {"Scenes"}, {"Scene Save"}, {"Scene Previous"}, {"Scene Next"}, {"Scene Play"}}},
      {"Display",
       {{"SetDisplayMode Wireframe"}, {"SetDisplayMode Shaded"}, {"SetDisplayMode Rendered"}, {"SetDisplayMode Ghosted"},
        {"SetDisplayMode XRay"}, {"|"}, {"Grid"}, {"Crosshair"}, {"ShowDir", "ShowDirOff"}, {"ShowEnds", "ShowEndsOff"},
        {"ShowEdges", "ShowEdgesOff"}, {"|"}, {"ClippingPlane"}, {"EnableClippingPlane", "DisableClippingPlane"},
        {"ClippingSections"}, {"|"}, {"ViewCaptureToFile"}, {"Fullscreen"}}},
      {"Select",
       {{"SelAll", "SelNone"}, {"Invert"}, {"SelLast"}, {"SelPrev"}, {"|"}, {"SelPt"}, {"SelCrv"}, {"SelOpenCrv"},
        {"SelClosedCrv"}, {"SelSrf"}, {"SelPolysrf"}, {"SelText"}, {"SelDim"}, {"|"}, {"SelLayer"}, {"SelColor"}, {"SelName"},
        {"SelGroup"}, {"SelDup"}, {"SelBoundary"}, {"SelChain"}, {"|"}, {"Lasso"}, {"SelCircular"}, {"SelFence"}, {"SelBrush", "SelBrushPoints"}, {"NamedSelections"}, {"|"}, {"SelectionFilterToggle"}}},
      {"Viewport Layout",
       {{"4View", "3View"}, {"MaxViewport"}, {"SplitViewportVertical", "SplitViewportHorizontal"}, {"NewViewport", "NewFloatingViewport"}, {"CloseViewport"}, {"NextViewport", "PrevViewport"}, {"LockViewport"}, {"SynchronizeViews"},
        {"CopyCPlaneToAll"}, {"NamedView"}, {"|"}, {"Layout", "Layouts"}, {"Detail", "FromDetail"}, {"DetailScale"}, {"DetailLock", "DetailUnlock"},
        {"LayoutProperties"}, {"PreviousPage"}, {"NextPage"}, {"Print"}, {"|"}, {"Sheet"}, {"TitleBlock"}, {"ExportPDF"}}},
      {"Visibility",
       {{"Hide", "Show"}, {"Show"}, {"ShowSelected"}, {"HideSwap"}, {"Isolate", "Unisolate"}, {"|"}, {"Lock", "Unlock"},
        {"Unlock"}, {"UnlockSelected"}, {"LockSwap"}, {"IsolateLock", "UnisolateLock"}, {"|"}, {"Layer", "LayerStateManager"}, {"OneLayerOn", "OneLayerOff"}}},
      {"Transform",
       {{"Move"}, {"Copy"}, {"Rotate", "Rotate3D"}, {"Scale"}, {"Scale2D"}, {"Scale1D"}, {"ScaleNU"}, {"Mirror"}, {"BoxEdit"},
        {"|"}, {"Orient"}, {"Orient3Pt"}, {"OrientOnSrf"}, {"OrientOnCrv"}, {"OrientCrvToEdge"}, {"RemapCPlane"}, {"Align"},
        {"Distribute"}, {"SetPt"}, {"ProjectToCPlane"}, {"|"}, {"Array"}, {"ArrayLinear"}, {"ArrayPolar"}, {"ArrayCrv"},
        {"ArraySrf"}, {"ArrayCrvOnSrf"}, {"|"}, {"Twist"}, {"Bend"}, {"Taper"}, {"Shear"}, {"Stretch"}, {"SoftMove"}, {"CageEdit", "ReleaseFromCage"},
        {"Maelstrom"}, {"Flow"}, {"FlowAlongSrf"}, {"Splop"}, {"Smooth"}}},
      {"Curve Tools",
       {{"Fillet", "FilletCorners"}, {"Chamfer"}, {"Connect"}, {"BlendCrv"}, {"ArcBlend"}, {"Offset"}, {"OffsetMultiple"}, {"TweenCurves"}, {"Extend"}, {"CloseCrv"}, {"Join"}, {"|"},
        {"Rebuild"}, {"RebuildCrvNonUniform"}, {"FitCrv"}, {"Fair"}, {"SimplifyCrv"}, {"ChangeDegree"}, {"InsertKnot"},
        {"RemoveKnot", "RemoveMultiKnot"}, {"InsertControlPoint"}, {"Weight"}, {"EndBulge"}, {"Match"}, {"CrvSeam"}, {"|"}, {"PointsOn", "PointsOff"}, {"EditPtOn", "InsertEditPoint"}, {"GCon"}, {"CurvatureGraph", "CurvatureGraphOff"}, {"Divide"},
        {"SubCrv"}, {"ExtractSubCrv"}, {"CurveBoolean"}, {"PlanarUnion"}, {"PlanarDifference"}, {"PlanarIntersection"},
        {"MatchCrvDir"}, {"ShowDir"}}},
      {"Surface Tools",
       {{"FilletSrf"}, {"ChamferSrf"}, {"BlendSrf"}, {"OffsetSrf"}, {"MatchSrf"}, {"MergeSrf"}, {"ConnectSrf"}, {"|"},
        {"Trim"}, {"Split"}, {"Untrim", "UntrimAll"}, {"ShrinkTrimmedSrf"}, {"ExtendSrf"}, {"SplitFace"}, {"SplitEdge"},
        {"MergeEdge"}, {"JoinEdge", "UnjoinEdge"}, {"SrfSeam"}, {"|"}, {"Rebuild"}, {"RebuildUV"}, {"RebuildEdges"}, {"ChangeDegree"}, {"InsertKnot"},
        {"InsertControlPoint"}, {"MoveUVN"}, {"PointsOn", "PointsOff"}, {"|"}, {"UnrollSrf"}, {"Squish"}, {"Smash"}, {"Flip"}, {"Zebra", "ZebraOff"},
        {"EMap", "EMapOff"}, {"CurvatureAnalysis", "CurvatureAnalysisOff"}, {"EdgeContinuity"}}},
      {"Solid Tools",
       {{"BooleanUnion"}, {"BooleanDifference"}, {"BooleanIntersection"}, {"BooleanSplit"}, {"Boolean2Objects"},
        {"CreateSolid"}, {"|"}, {"FilletEdge"}, {"BlendEdge"}, {"ChamferEdge"}, {"Shell"}, {"Cap"}, {"ExtractSrf"},
        {"MoveFace", "PushPull"}, {"Boss", "Rib"}, {"MergeCoplanarFace", "MergeAllCoplanarFaces"}, {"WireCut"}, {"SplitByPlane"}, {"|"}, {"RoundHole"}, {"MakeHole"}, {"PlaceHole"}, {"RevolvedHole"}, {"MoveHole"},
        {"CopyHole"}, {"RotateHole"}, {"MirrorHole"}, {"ArrayHole"}, {"ArrayHolePolar"}, {"UntrimHoles"}}},
      {"Mesh Tools",
       {{"MeshBooleanUnion"}, {"MeshBooleanDifference"}, {"MeshBooleanIntersection"}, {"MeshBooleanSplit"}, {"MeshSplit", "SplitMeshWithCurve"}, {"MeshTrim"}, {"OffsetMesh"}, {"|"},
        {"MeshRepair", "Check"}, {"FillMeshHole", "FillMeshHoles"}, {"MatchMeshEdge"}, {"UnifyMeshNormals", "Flip"}, {"Weld", "WeldEdge"}, {"Unweld", "UnweldEdge"}, {"|"}, {"ReduceMesh"},
        {"TriangulateMesh", "QuadrangulateMesh"}, {"SwapMeshEdge"}, {"SplitMeshEdge"}, {"CollapseMeshEdge", "CollapseMeshFace"}, {"ExtractMeshFaces", "DeleteMeshFaces"},
        {"ExtractConnectedMeshFaces"}, {"MeshOutline"}, {"MeshToNURB"}, {"PolygonCount"}}},
      {"Sculpt",
       {{"Sculpt", "SculptCancel"}, {"|"}, {"SculptBrush Standard"}, {"SculptBrush Clay", "SculptBrush ClayBuildup"}, {"SculptBrush Move", "SculptBrush SnakeHook"},
        {"SculptBrush Smooth"}, {"SculptBrush Inflate", "SculptBrush Pinch"}, {"SculptBrush DamStandard", "SculptBrush Crease"}, {"SculptBrush Flatten", "SculptBrush hPolish"},
        {"SculptBrush TrimDynamic"}, {"SculptBrush Layer", "SculptBrush Nudge"}, {"SculptBrush Mask"}, {"Sculptris"}, {"|"}, {"DynaMesh"}, {"ZRemesher"}, {"DecimationMaster"}, {"DivideMesh"}, {"|"},
        {"FillMeshHoles", "FillMeshHole"}, {"Weld", "Unweld"}, {"MeshRepair", "Check"}, {"UnifyMeshNormals"}, {"PolygonCount"}}},
      {"Wrap",
       {{"ReverseEngineer"}, {"|"}, {"MeshDoctor"}, {"DetectContours"}, {"ConstructPatches"}, {"ConstructGrids"}, {"FitSurfaces"}, {"AutoSurface"}, {"|"}, {"ExactSurface"}, {"|"},
        {"SurfaceDeviation"}, {"Export"}}},
      {"SubD Tools",
       {{"ExtrudeSubD"}, {"Inset"}, {"Bevel"}, {"InsertEdge", "SubDExpandEdges"}, {"InsertPoint"}, {"SubDivide"}, {"Slide"}, {"Bridge"}, {"Fill"}, {"Stitch"}, {"DeleteFaces"}, {"|"},
        {"Crease", "RemoveCrease"}, {"SubDDisplayToggle"}, {"Reflect", "RemoveSymmetry"}, {"OffsetSubD"}, {"RepairSubD"}, {"ToNURBS"}, {"|"},
        {"SelEdgeLoop", "SelEdgeRing"}, {"SelFaceLoop", "SelFacesToBoundary"}, {"SelSubD"}, {"SubDFaceEdgeVertexToggle"}, {"PointsOn", "PointsOff"}}},
      {"Render Tools",
       {{"Render", "RenderPreview"}, {"RenderWindow", "RenderInWindow"}, {"RenderArctic"}, {"SetDisplayMode Rendered", "SetDisplayMode Shaded"}, {"|"},
        {"Lights", "SelLight"}, {"EditLightByLooking"}, {"RenderSettings"}, {"PlayAnimation", "RecordAnimation"}, {"|"}, {"Materials", "Libraries"}, {"AssignMaterial", "MaterialByLayer"}, {"ApplyDecal", "RemoveDecal"},
        {"AssignMaterialToFaces", "RemoveFaceMaterials"}, {"AssignMaterialToLayer"}, {"AssignTexture"}, {"SelMaterialName", "SelRenderColor"},
        {"|"}, {"ApplyPlanarMapping"}, {"ApplyBoxMapping"}, {"ApplyCylindricalMapping"}, {"ApplySphericalMapping"},
        {"ApplySurfaceMapping", "ApplyCustomMapping"}, {"Unwrap", "PackTextures"}, {"UVEditor"}, {"MappingWidget", "MappingWidgetOff"},
        {"GrainDirection", "ApplyOcsMapping"}, {"MatchMapping"}, {"RemoveMappingChannel"}, {"|"}, {"ViewCaptureToFile"}}},
      {"Drafting",
       {{"AnnotationStyles"}, {"MatchAnnotation"}, {"SetText"}, {"FindText"}, {"ScaleTextHeight"}, {"ConvertDots"}, {"DimMoveText", "DimRecenterText"},
        {"DimRemoveOverrides", "SelDimOverride"}, {"|"}, {"HatchEdit"}, {"HatchBase"}, {"Arrowhead"}, {"|"}, {"SectionZ"}, {"FlatProfile"}, {"ProjectToCPlane"},
        {"|"}, {"DetailScale"}, {"DetailLock", "DetailUnlock"}, {"LayoutProperties"}, {"Print"}}},
      {"Analyze",
       {{"Distance"}, {"Length"}, {"Angle"}, {"Radius", "Diameter"}, {"BoundingBox"}, {"Area"}, {"Volume"}, {"AreaCentroid"},
        {"VolumeCentroid"}, {"EvaluatePt"}, {"|"}, {"Curvature"}, {"CurvatureGraph", "CurvatureGraphOff"}, {"CrvDeviation"},
        {"Zebra", "ZebraOff"}, {"EMap", "EMapOff"}, {"DraftAngleAnalysis", "DraftAngleAnalysisOff"},
        {"ShowEdges", "ShowEdgesOff"}, {"ShowDir", "ShowDirOff"}, {"|"}, {"What"}, {"List"}, {"Check"}, {"SelBadObjects"}}}};
  return t;
}

const std::vector<ToolTab>& bimTabs() {
  static const std::vector<ToolTab> t = {
      {"BIM",
       {{"SectionZ"}, {"SplitByPlane"}, {"|"}, {"CurrentLevel"}, {"Level"}, {"|"}, {"IfcClass"}, {"Material"}, {"SetUserText"}, {"|"},
        {"Schedule"}, {"Volume"}, {"Area"}, {"ExportIFC"}, {"|"}, {"SendToLapin"}}}};
  return t;
}

// The tools down the left side: each may open a flyout of its relatives.
struct SideTool {
  ToolButton tool;
  std::vector<ToolButton> flyout;
};
const std::vector<SideTool>& sideTools() {
  static const std::vector<SideTool> t = {
      {{"Cancel"}, {}},
      {{"Point", "Points"}, {{"Point"}, {"Points"}, {"PointGrid"}, {"Divide"}, {"ExtractPt"}, {"ClosestPt"}, {"AreaCentroid"}}},
      {{"Polyline", "Lines"}, {{"Line"}, {"Polyline"}, {"Lines"}, {"LineThroughPt"}, {"CurveThroughPolyline"}}},
      {{"Curve", "CurveThroughPt"},
       {{"Curve"}, {"InterpCrv"}, {"InterpCrvOnSrf"}, {"CurveThroughPt"}, {"Helix"}, {"Spiral"}, {"Conic"}, {"Parabola"},
        {"Hyperbola"}, {"Catenary"}}},
      {{"Circle"}, {{"Circle"}, {"Circle 2Point"}, {"Circle 3Point"}, {"Circle Vertical"}, {"Circle FitPoints"}}},
      {{"Ellipse"}, {{"Ellipse"}, {"Ellipse Diameter"}, {"Ellipse Corner"}, {"Ellipse FromFoci"}}},
      {{"Arc"}, {{"Arc"}, {"ArcBlend"}}},
      {{"Rectangle"}, {{"Rectangle"}, {"Rectangle 3Point"}, {"Rectangle Center"}, {"Rectangle Vertical"}, {"Rectangle EdgeMidpoint"}, {"Rectangle Rounded"}}},
      {{"Polygon"}, {{"Polygon"}, {"Polygon Edge"}, {"Polygon Star"}}},
      {{"Fillet"},
       {{"Fillet"}, {"FilletCorners"}, {"Chamfer"}, {"Connect"}, {"BlendCrv"}, {"ArcBlend"}, {"Offset"}, {"OffsetMultiple"}, {"Extend"}, {"CloseCrv"}, {"Rebuild"},
        {"FitCrv"}, {"SimplifyCrv"}, {"CurveBoolean"}}},
      {{"SrfPt"},
       {{"SrfPt"}, {"EdgeSrf"}, {"PlanarSrf"}, {"NetworkSrf"}, {"Loft"}, {"Patch"}, {"Drape"}, {"Heightfield"}, {"SrfPtGrid"},
        {"Plane"}, {"ExtrudeCrv"}, {"ExtrudeCrvAlongCrv"}, {"ExtrudeCrvToPoint"}, {"ExtrudeCrvTapered"}, {"Fin"}, {"Ribbon"},
        {"Sweep1"}, {"Sweep2"}, {"Revolve"}, {"RailRevolve"}, {"DevLoft"}}},
      {{"FilletSrf"},
       {{"FilletSrf"}, {"ChamferSrf"}, {"BlendSrf"}, {"MatchSrf"}, {"MergeSrf"}, {"ExtendSrf"}, {"OffsetSrf"}, {"Rebuild"},
        {"ChangeDegree"}, {"Untrim"}, {"ShrinkTrimmedSrf"}, {"UnrollSrf"}, {"Squish"}}},
      {{"Box"},
       {{"Box"}, {"Cylinder"}, {"Sphere"}, {"Ellipsoid"}, {"Paraboloid"}, {"Cone"}, {"TruncatedCone"}, {"Pyramid"},
        {"TruncatedPyramid"}, {"Tube"}, {"Torus"}, {"Pipe"}, {"ExtrudeCrv"}, {"ExtrudeSrf"}, {"ExtrudeSrfToPoint"},
        {"ExtrudeSrfTapered"}, {"ExtrudeSrfAlongCrv"}}},
      {{"BooleanUnion"},
       {{"BooleanUnion"}, {"BooleanDifference"}, {"BooleanIntersection"}, {"BooleanSplit"}, {"Boolean2Objects"},
        {"CreateSolid"}, {"FilletEdge"}, {"BlendEdge"}, {"ChamferEdge"}, {"Shell"}, {"Cap"}, {"ExtractSrf"}, {"MoveFace"},
        {"RoundHole"}, {"MakeHole"}, {"PlaceHole"}, {"ArrayHole"}}},
      {{"SubDBox"},
       {{"SubDBox"}, {"SubDSphere"}, {"SubDCylinder"}, {"SubDCone"}, {"SubDTorus"}, {"SubDPlane"}, {"SubDLoft"}, {"MultiPipe"}, {"ToSubD"}, {"QuadRemesh"},
        {"ExtrudeSubD"}, {"Inset"}, {"Bevel"}, {"InsertEdge"}, {"SubDivide"}, {"Bridge"}, {"Fill"}, {"Crease"}, {"RemoveCrease"}, {"SubDDisplayToggle"}, {"ToNURBS"}}},
      {{"Mesh"},
       {{"Mesh"}, {"MeshBox"}, {"MeshSphere"}, {"MeshCylinder"}, {"MeshCone"}, {"MeshTorus"}, {"MeshPlane"}, {"3DFace"}, {"MeshPolyline"}, {"PlanarMesh"},
        {"MeshPatch"}, {"MeshRepair"}, {"ReduceMesh"}, {"MeshBooleanUnion"}, {"MeshBooleanDifference"}, {"MeshSplit"}, {"Weld"}, {"Unweld"}, {"MeshToNURB"}}},
      {{"Project"},
       {{"Project"}, {"Pull"}, {"Intersect"}, {"IntersectTwoSets"}, {"DupEdge"}, {"DupBorder"}, {"DupFaceBorder"},
        {"ExtractIsocurve"}, {"Contour"}, {"Section"}, {"Silhouette"}, {"Make2D"}, {"CreateUVCrv"}, {"ApplyCrv"}}},
      {{"Join"}, {}},
      {{"Explode", "ExtractSrf"}, {}},
      {{"Trim", "Untrim"}, {}},
      {{"Split", "SplitByPlane"}, {}},
      {{"Block", "BlockManager"}, {{"Block"}, {"Insert"}, {"BlockManager"}, {"BlockEdit"}, {"ReplaceBlock"}, {"AddObjectsToBlock"}, {"CreateUniqueBlock"}, {"ExplodeBlock"}, {"BlockResetScale"}}},
      {{"Group", "Ungroup"}, {{"Group"}, {"Ungroup"}, {"UngroupAll"}, {"AddToGroup"}, {"RemoveFromGroup"}, {"SetGroupName"}, {"SelGroup"}}},
      {{"PointsOn", "PointsOff"}, {{"PointsOn"}, {"PointsOff"}, {"InsertKnot"}, {"RemoveKnot"}, {"InsertKink"}, {"RemoveControlPoint"}, {"Weight"}, {"Smooth"}}},
      {{"Move"}, {}},
      {{"Copy"}, {}},
      {{"Rotate", "Rotate3D"}, {}},
      {{"Scale", "Scale1D"}, {{"Scale"}, {"Scale2D"}, {"Scale1D"}, {"ScaleNU"}}},
      {{"Mirror"}, {}},
      {{"Array", "ArrayPolar"},
       {{"Array"}, {"ArrayLinear"}, {"ArrayPolar"}, {"ArrayCrv"}, {"ArraySrf"}, {"ArrayCrvOnSrf"}, {"Align"}, {"Distribute"},
        {"Orient"}, {"Orient3Pt"}, {"OrientOnSrf"}, {"SetPt"}, {"Twist"}, {"Bend"}, {"Taper"}, {"Shear"}, {"Flow"},
        {"FlowAlongSrf"}}},
      {{"Text", "SetText"},
       {{"Text"}, {"SetText"}, {"Leader"}, {"Table"}, {"Dot"}, {"TextObject"}, {"FindText"}, {"ScaleTextHeight"}, {"MatchAnnotation"},
        {"AnnotationStyles"}}},
      {{"Dim", "DimAligned"},
       {{"Dim"}, {"DimAligned"}, {"DimRotated"}, {"DimAngle"}, {"DimRadius"}, {"DimDiameter"}, {"DimOrdinate"}, {"Centermark"},
        {"DimCurveLength"}, {"DimArea"}, {"DimVolume"}, {"DimCreaseAngle"}, {"Leader"}, {"AnnotationStyles"}}},
      {{"Hatch", "HatchEdit"}, {{"Hatch"}, {"HatchEdit"}, {"HatchBase"}, {"HatchBoundary"}, {"RevCloud"}, {"Arrowhead"}}},
      {{"Check", "SelBadObjects"}, {{"Check"}, {"What"}, {"List"}, {"Distance"}, {"Length"}, {"Angle"}, {"Radius"}, {"Area"}, {"Volume"}, {"BoundingBox"}, {"CurvatureGraph"}, {"Zebra"}, {"EMap"}}},
  };
  return t;
}


// The left side of a tab that makes things: the ways of making them. It shows in the place of "Main" while
// that tab is the picked one; the other tabs keep "Main" there.
struct SideSet {
  const char* name;
  const char* tab;
  std::vector<SideTool> tools;
};
const std::vector<SideSet>& sideSets() {
  // What is wanted whatever is being made.
  static const auto withCommon = [](std::vector<SideTool> t) {
    for (const char* k : {"|", "Join"}) t.push_back({{k}, {}});
    t.push_back({{"Explode", "ExtractSrf"}, {}});
    t.push_back({{"Trim", "Untrim"}, {}});
    t.push_back({{"Split", "SplitByPlane"}, {}});
    for (const char* k : {"Move", "Copy"}) t.push_back({{k}, {}});
    t.push_back({{"Rotate", "Rotate3D"}, {}});
    t.push_back({{"Scale", "Scale1D"}, {{"Scale"}, {"Scale2D"}, {"Scale1D"}, {"ScaleNU"}}});
    return t;
  };
  static const std::vector<SideSet> s = {
      {"Make Curves", "Curve Tools", withCommon({
          {{"Cancel"}, {}},
          {{"Point", "Points"}, {{"Point"}, {"Points"}, {"PointGrid"}, {"Divide"}, {"ExtractPt"}, {"ClosestPt"}, {"AreaCentroid"}}},
          {{"Line", "Lines"}, {{"Line"}, {"Lines"}, {"LineThroughPt"}}},
          {{"Polyline"}, {{"Polyline"}, {"CurveThroughPolyline"}}},
          {{"Curve"}, {{"Curve"}, {"CurveThroughPt"}, {"HandleCurve"}, {"Sketch"}}},
          {{"InterpCrv", "InterpCrvOnSrf"}, {{"InterpCrv"}, {"InterpCrvOnSrf"}}},
          {{"Circle"}, {{"Circle"}, {"Circle 2Point"}, {"Circle 3Point"}, {"Circle Vertical"}, {"Circle FitPoints"}}},
          {{"Arc"}, {{"Arc"}, {"ArcBlend"}}},
          {{"Ellipse"}, {{"Ellipse"}, {"Ellipse Diameter"}, {"Ellipse Corner"}, {"Ellipse FromFoci"}}},
          {{"Rectangle"}, {{"Rectangle"}, {"Rectangle 3Point"}, {"Rectangle Center"}, {"Rectangle Vertical"}, {"Rectangle EdgeMidpoint"}, {"Rectangle Rounded"}}},
          {{"Polygon"}, {{"Polygon"}, {"Polygon Edge"}, {"Polygon Star"}}},
          {{"Helix", "Spiral"}, {{"Helix"}, {"Spiral"}}},
          {{"Conic"}, {{"Conic"}, {"Parabola"}, {"Parabola3Pt"}, {"Hyperbola"}, {"Catenary"}}},
          {{"BlendCrv", "ArcBlend"}, {{"BlendCrv"}, {"ArcBlend"}, {"Connect"}, {"TweenCurves"}}},
          {{"Offset", "OffsetMultiple"}, {{"Offset"}, {"OffsetMultiple"}, {"OffsetCrvOnSrf"}, {"OffsetNormal"}}},
          {{"DupEdge", "DupBorder"}, {{"DupEdge"}, {"DupBorder"}, {"DupFaceBorder"}, {"ExtractIsocurve"}, {"ExtractWireframe"}}},
          {{"Project", "Pull"}, {{"Project"}, {"Pull"}, {"ApplyCrv"}, {"CreateUVCrv"}}},
          {{"Intersect"}, {{"Intersect"}, {"IntersectTwoSets"}, {"Contour"}, {"Section"}, {"Silhouette"}, {"Make2D"}}},
          {{"TextObject"}, {}},
      })},
      {"Make Surfaces", "Surface Tools", withCommon({
          {{"Cancel"}, {}},
          {{"SrfPt"}, {{"SrfPt"}, {"SrfPtGrid"}, {"SrfControlPtGrid"}}},
          {{"EdgeSrf"}, {}},
          {{"PlanarSrf"}, {}},
          {{"Plane"}, {{"Plane"}, {"PlaneThroughPt"}, {"CutPlane"}}},
          {{"ExtrudeCrv", "ExtrudeCrvAlongCrv"}, {{"ExtrudeCrv"}, {"ExtrudeCrvAlongCrv"}, {"ExtrudeCrvToPoint"}, {"ExtrudeCrvTapered"}}},
          {{"Loft", "DevLoft"}, {{"Loft"}, {"DevLoft"}}},
          {{"NetworkSrf"}, {}},
          {{"Sweep1"}, {}},
          {{"Sweep2"}, {}},
          {{"Revolve", "RailRevolve"}, {{"Revolve"}, {"RailRevolve"}}},
          {{"Patch"}, {}},
          {{"Drape"}, {}},
          {{"Heightfield"}, {}},
          {{"Ribbon", "RibbonOffset"}, {{"Ribbon"}, {"RibbonOffset"}}},
          {{"Fin"}, {}},
          {{"TweenSurfaces"}, {}},
      })},
      {"Make Solids", "Solid Tools", withCommon({
          {{"Cancel"}, {}},
          {{"Box"}, {}},
          {{"Sphere"}, {{"Sphere"}, {"SphereTangentToThreeSurfaces"}}},
          {{"Ellipsoid"}, {}},
          {{"Cylinder"}, {}},
          {{"Tube"}, {}},
          {{"Cone", "TruncatedCone"}, {{"Cone"}, {"TruncatedCone"}}},
          {{"Pyramid", "TruncatedPyramid"}, {{"Pyramid"}, {"TruncatedPyramid"}}},
          {{"Torus"}, {}},
          {{"Pipe"}, {}},
          {{"Paraboloid"}, {}},
          {{"TextObject"}, {}},
          {{"ExtrudeSrf", "ExtrudeSrfTapered"}, {{"ExtrudeSrf"}, {"ExtrudeSrfTapered"}, {"ExtrudeSrfToPoint"}, {"ExtrudeSrfAlongCrv"}}},
          {{"ExtrudeCrv", "ExtrudeCrvTapered"}, {{"ExtrudeCrv"}, {"ExtrudeCrvTapered"}, {"ExtrudeCrvToPoint"}, {"ExtrudeCrvAlongCrv"}}},
      })},
      {"Make Meshes", "Mesh Tools", withCommon({
          {{"Cancel"}, {}},
          {{"Mesh"}, {}},
          {{"MeshBox"}, {}},
          {{"MeshSphere", "MeshEllipsoid"}, {{"MeshSphere"}, {"MeshEllipsoid"}}},
          {{"MeshCylinder"}, {}},
          {{"MeshCone", "MeshTruncatedCone"}, {{"MeshCone"}, {"MeshTruncatedCone"}}},
          {{"MeshTorus"}, {}},
          {{"MeshPlane", "3DFace"}, {{"MeshPlane"}, {"3DFace"}}},
          {{"MeshPolyline", "PlanarMesh"}, {{"MeshPolyline"}, {"PlanarMesh"}}},
          {{"MeshPatch", "MeshFromPoints"}, {{"MeshPatch"}, {"MeshFromPoints"}, {"MeshFromLines"}}},
          {{"ShrinkWrap"}, {}},
          {{"ExtrudeMesh"}, {}},
          {{"DupMeshEdge", "DupMeshHoleBoundary"}, {{"DupMeshEdge"}, {"DupMeshHoleBoundary"}, {"ExtractRenderMesh"}}},
      })},
      {"Make SubD", "SubD Tools", withCommon({
          {{"Cancel"}, {}},
          {{"SubDBox"}, {}},
          {{"SubDSphere", "SubDEllipsoid"}, {{"SubDSphere"}, {"SubDEllipsoid"}}},
          {{"SubDCylinder"}, {}},
          {{"SubDCone", "SubDTruncatedCone"}, {{"SubDCone"}, {"SubDTruncatedCone"}}},
          {{"SubDTorus"}, {}},
          {{"SubDPlane"}, {}},
          {{"SubDLoft"}, {}},
          {{"SubDSweep1", "SubDSweep2"}, {{"SubDSweep1"}, {"SubDSweep2"}}},
          {{"MultiPipe"}, {}},
          {{"ToSubD"}, {}},
          {{"QuadRemesh"}, {}},
      })},
      {kWrapSide, "Wrap", {                            // its settings stand there instead where names do (wrap_side.cpp)
          {{"Cancel"}, {}},
          {{"AutoSurface"}, {}},
          {{"MeshDoctor"}, {}},
          {{"DetectContours"}, {}},
          {{"ConstructPatches"}, {}},
          {{"ConstructGrids"}, {}},
          {{"FitSurfaces"}, {}},
          {{"SurfaceDeviation"}, {}},
          {{"Export"}, {}},
          {{"ExactSurface"}, {}},
      }},
      {"Make Lights", "Render Tools", {
          {{"Cancel"}, {}},
          {{"PointLight"}, {}},
          {{"Spotlight"}, {}},
          {{"LinearLight"}, {}},
          {{"RectangularLight"}, {}},
          {{"DirectionalLight"}, {}},
          {{"Sun"}, {}},
          {{"Environments"}, {}},
          {{"GroundPlane"}, {}},
          {{"|"}, {}},
          {{"Move"}, {}},
          {{"Copy"}, {}},
          {{"Rotate", "Rotate3D"}, {}},
      }},
      {"Make Notes", "Drafting", {
          {{"Cancel"}, {}},
          {{"Dim"}, {}},
          {{"DimAligned"}, {}},
          {{"DimRotated"}, {}},
          {{"DimAngle"}, {}},
          {{"DimRadius", "DimDiameter"}, {{"DimRadius"}, {"DimDiameter"}}},
          {{"DimOrdinate"}, {}},
          {{"Centermark"}, {}},
          {{"DimArea", "DimVolume"}, {{"DimArea"}, {"DimVolume"}, {"DimCurveLength"}, {"DimCreaseAngle"}}},
          {{"Text"}, {{"Text"}, {"TextObject"}}},
          {{"Leader"}, {}},
          {{"Table"}, {}},
          {{"Dot"}, {}},
          {{"Hatch", "HatchBoundary"}, {{"Hatch"}, {"HatchBoundary"}}},
          {{"RevCloud"}, {}},
          {{"Make2D"}, {}},
          {{"Section"}, {}},
          {{"Layout", "Layouts"}, {{"Layout"}, {"Detail"}, {"FromDetail"}, {"AddTitleBlock"}, {"Sheet"}, {"TitleBlock"}}},
          {{"|"}, {}},
          {{"Line", "Lines"}, {}},
          {{"Polyline"}, {}},
          {{"Rectangle"}, {{"Rectangle"}, {"Rectangle 3Point"}, {"Rectangle Center"}, {"Rectangle Vertical"}, {"Rectangle EdgeMidpoint"}, {"Rectangle Rounded"}}},
          {{"Circle"}, {{"Circle"}, {"Circle 2Point"}, {"Circle 3Point"}, {"Circle Vertical"}, {"Circle FitPoints"}}},
          {{"Move"}, {}},
          {{"Copy"}, {}},
      }},
      {"Make BIM", "BIM", withCommon({
          {{"Cancel"}, {}},
          {{"Wall"}, {}},
          {{"Slab"}, {}},
          {{"Column"}, {}},
          {{"ExtrudeCrv"}, {}},
          {{"AddLevel"}, {}},
          {{"|"}, {}},
          {{"Line", "Lines"}, {}},
          {{"Polyline"}, {}},
          {{"Rectangle"}, {{"Rectangle"}, {"Rectangle 3Point"}, {"Rectangle Center"}, {"Rectangle Vertical"}, {"Rectangle EdgeMidpoint"}, {"Rectangle Rounded"}}},
          {{"Circle"}, {{"Circle"}, {"Circle 2Point"}, {"Circle 3Point"}, {"Circle Vertical"}, {"Circle FitPoints"}}},
          {{"Arc"}, {}},
      })},
  };
  return s;
}

Tool tool(const ToolButton& b) {
  Tool t;
  t.left = b.left;
  if (b.right) t.right = b.right;
  return t;
}
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

using nlohmann::json;
const char* const kEdges[] = {"top", "left", "right", "bottom", "float"};

json toJson(const Tool& t) {
  json j{{"left", t.left}};
  if (!t.right.empty()) j["right"] = t.right;
  if (!t.icon.empty()) j["icon"] = t.icon;
  if (!t.tip.empty()) j["tip"] = t.tip;
  if (t.big) j["big"] = true;
  if (!t.name.empty()) j["name"] = t.name;
  for (auto& m : t.more) j["more"].push_back(toJson(m));
  return j;
}
Tool toTool(const json& j, int depth = 0) {
  Tool t;
  t.left = j.at("left").get<std::string>();
  t.right = j.value("right", "");
  t.icon = j.value("icon", "");
  t.tip = j.value("tip", "");
  t.big = j.value("big", false);
  t.name = j.value("name", "");
  if (depth < 2 && j.contains("more"))
    for (auto& m : j["more"]) t.more.push_back(toTool(m, depth + 1));
  return t;
}

}  // namespace

BarLayout standardBars(bool bim, bool named) {
  BarLayout l;
  l.named = named;
  BarGroup top, side;
  Toolbar main;
  main.name = "Main";
  for (auto& s : sideTools()) {
    main.tools.push_back(tool(s.tool));
    for (auto& k : s.flyout) main.tools.back().more.push_back(tool(k));
  }
  if (named) l.bars = ribbonBars(bim, &main);
  else
    for (auto& t : bim ? bimTabs() : modelTabs()) {
      Toolbar b;
      b.name = t.name;
      for (auto& k : t.tools) b.tools.push_back(tool(k));
      l.bars.push_back(std::move(b));
    }
  for (auto& b : l.bars) top.bars.push_back(b.name);
  if (named)                                          // what changes things is in the ribbon there
    std::erase_if(main.tools, [&](const Tool& t) {
      const auto home = std::find_if(l.bars.begin(), l.bars.end(), [](auto& b) { return b.name == "Home"; });
      return home != l.bars.end() && std::any_of(home->tools.begin(), home->tools.end(), [&](auto& k) { return k.left == t.left; });
    });
  l.bars.push_back(std::move(main));
  for (auto& set : sideSets()) {
    if (bim != (std::string(set.tab) == "BIM")) continue;
    Toolbar b;
    b.name = set.name;
    for (auto& k : set.tools) {
      if (named && std::string(k.tool.left) == "|") {
        if (bim) continue;
        break;
      }
      b.tools.push_back(tool(k.tool));
      for (auto& m : k.flyout) b.tools.back().more.push_back(tool(m));
    }
    if (named && bim)                                 // the same for the building tools
      std::erase_if(b.tools, [&](const Tool& t) { return std::any_of(l.bars[0].tools.begin(), l.bars[0].tools.end(), [&](auto& k) { return k.left == t.left; }); });
    l.bars.push_back(std::move(b));
  }
  side.bars = {"Main"};
  side.edge = Edge::Left;
  l.groups = {top, side};
  l.picked = top.current();
  return l;
}

// The Structural screen: its own ribbon (with or without names, the same) and nothing at the side.
BarLayout structuralBars(bool named) {
  BarLayout l;
  l.named = named;
  BarGroup top;
  l.bars = structuralRibbon(nullptr);
  for (auto& b : l.bars) top.bars.push_back(b.name);
  l.groups = {top};
  l.picked = top.current();
  return l;
}

Toolbar* BarLayout::find(const std::string& name) {
  const std::string n = lower(name);
  if (n.empty()) return nullptr;
  for (auto& b : bars) if (lower(b.name) == n) return &b;
  for (auto& b : bars) if (lower(b.name).rfind(n, 0) == 0) return &b;
  return nullptr;
}

std::pair<int, int> BarLayout::where(const std::string& name) const {
  for (std::size_t g = 0; g < groups.size(); ++g)
    for (std::size_t i = 0; i < groups[g].bars.size(); ++i)
      if (groups[g].bars[i] == name) return {int(g), int(i)};
  return {-1, -1};
}

void BarLayout::tidy() {
  for (auto& g : groups) g.open = std::clamp(g.open, 0, std::max(0, int(g.bars.size()) - 1));
  std::erase_if(groups, [](const BarGroup& g) { return g.bars.empty(); });
}

std::string sideOf(const std::string& tab) {
  for (auto& s : sideSets())
    if (tab == s.tab || tab == ribbonTab(s.tab)) return s.name;
  return "";
}

bool isSideSet(const std::string& name) {
  return std::any_of(sideSets().begin(), sideSets().end(), [&](auto& s) { return name == s.name; });
}

std::string tabOf(const std::string& set, bool named) {
  for (auto& s : sideSets())
    if (set == s.name) return named ? ribbonTab(s.tab) : s.tab;
  return "";
}

std::string BarLayout::shownIn(const BarGroup& g) const {
  const std::string own = g.current();
  if (!follow || own != "Main") return own;
  std::string tab = picked;
  if (!shown(tab))                                    // hidden since: the one that is open at the top
    for (auto& k : groups)
      if (k.edge == Edge::Top) { tab = k.current(); break; }
  const std::string set = sideOf(tab);
  // A set the user has put somewhere of its own is not shown twice.
  if (set.empty() || shown(set) || !find(set)) return own;
  return set;
}

void BarLayout::pick(int group, int tab) {
  if (group < 0 || group >= int(groups.size()) || tab < 0 || tab >= int(groups[std::size_t(group)].bars.size())) return;
  groups[std::size_t(group)].open = tab;
  picked = groups[std::size_t(group)].current();
}

void BarLayout::open(const std::string& name) {
  picked = name;
  auto [g, i] = where(name);
  if (g >= 0) return void(groups[std::size_t(g)].open = i);
  for (std::size_t k = 0; k < groups.size(); ++k)
    if (groups[k].edge == Edge::Top) {
      groups[k].bars.push_back(name);
      groups[k].open = int(groups[k].bars.size()) - 1;
      return;
    }
  place({name}, Edge::Top);
}

void BarLayout::hide(const std::string& name) {
  auto [g, i] = where(name);
  if (g < 0) return;
  auto& k = groups[std::size_t(g)];
  k.bars.erase(k.bars.begin() + i);
  if (k.open > i) --k.open;
  tidy();
}

void BarLayout::join(const std::string& name, int group, int place) {
  if (group < 0 || group >= int(groups.size())) return;
  auto [g, i] = where(name);
  auto& to = groups[std::size_t(group)];
  if (g == group && place > i) --place;
  if (g >= 0) {
    auto& k = groups[std::size_t(g)];
    k.bars.erase(k.bars.begin() + i);
    if (g != group && k.open > i) --k.open;
  }
  place = std::clamp(place, 0, int(to.bars.size()));
  to.bars.insert(to.bars.begin() + place, name);
  to.open = place;
  tidy();
}

void BarLayout::place(const std::vector<std::string>& names, Edge edge, Spot pos, Spot size) {
  for (auto& n : names) hide(n);
  BarGroup g;
  g.bars = names;
  g.edge = edge, g.pos = pos, g.size = size;
  groups.push_back(std::move(g));
}

void BarLayout::dockGroup(int group, Edge edge) {
  if (group < 0 || group >= int(groups.size())) return;
  BarGroup g = groups[std::size_t(group)];
  groups.erase(groups.begin() + group);
  g.edge = edge;
  groups.push_back(std::move(g));
}

void BarLayout::mergeGroup(int from, int into, int place) {
  if (from < 0 || into < 0 || from == into || from >= int(groups.size()) || into >= int(groups.size())) return;
  auto& a = groups[std::size_t(from)];
  auto& b = groups[std::size_t(into)];
  place = std::clamp(place, 0, int(b.bars.size()));
  b.bars.insert(b.bars.begin() + place, a.bars.begin(), a.bars.end());
  b.open = place + a.open;
  a.bars.clear();
  tidy();
}

Toolbar& BarLayout::add(const std::string& name) {
  std::string n = name.empty() ? "My tools" : name, u = n;
  auto taken = [&](const std::string& s) { return std::any_of(bars.begin(), bars.end(), [&](auto& b) { return lower(b.name) == lower(s); }); };
  for (int i = 2; taken(u); ++i) u = n + " " + std::to_string(i);
  bars.push_back({u, {}, true});
  return bars.back();
}

bool BarLayout::rename(const std::string& name, const std::string& to) {
  if (to.empty() || std::any_of(bars.begin(), bars.end(), [&](auto& b) { return b.name != name && lower(b.name) == lower(to); })) return false;
  for (auto& b : bars)
    if (b.name == name) {
      if (!standardPlace(name).empty()) return false;       // Akriti's own keep their names, or an update would bring them back
      b.name = to, b.own = true;
      for (auto& g : groups) std::replace(g.bars.begin(), g.bars.end(), name, to);
      return true;
    }
  return false;
}

void BarLayout::remove(const std::string& name) {
  for (int screen : {0, 1, 2}) {
    const BarLayout s = screen == 2 ? structuralBars(named) : standardBars(screen == 1, named);
    for (auto& b : s.bars)
      if (b.name == name) {
        for (auto& k : bars) if (k.name == name) k = b;
        return;
      }
  }
  hide(name);
  std::erase_if(bars, [&](auto& b) { return b.name == name; });
}

void BarLayout::insert(const std::string& bar, int at, Tool t) {
  for (auto& b : bars)
    if (b.name == bar) {
      b.tools.insert(b.tools.begin() + std::clamp(at, 0, int(b.tools.size())), std::move(t));
      b.own = true;
      return;
    }
}

Tool BarLayout::take(const std::string& bar, int at) {
  for (auto& b : bars)
    if (b.name == bar && at >= 0 && at < int(b.tools.size())) {
      Tool t = std::move(b.tools[std::size_t(at)]);
      b.tools.erase(b.tools.begin() + at);
      b.own = true;
      return t;
    }
  return {};
}

std::string standardPlace(const std::string& name) {
  for (bool bim : {false, true})
    for (auto& t : bim ? bimTabs() : modelTabs())
      if (name == t.name || name == ribbonTab(t.name)) return bim ? "BIM" : "Model";
  for (auto& s : sideSets())
    if (name == s.name) return std::string(s.tab) == "BIM" ? "BIM" : "Model";
  return name == "Main" ? "Model" : "";
}

std::string BarLayout::text() const {
  json j{{"version", 1}, {"follow", follow}, {"picked", picked}, {"locked", locked}, {"button", button}, {"side", side}, {"wrap", wrap}, {"bars", json::array()}, {"groups", json::array()}, {"known", json::array()}};
  for (auto& b : bars) {
    if (!standardPlace(b.name).empty()) j["known"].push_back(b.name);
    if (!b.own) continue;
    json k{{"name", b.name}, {"tools", json::array()}};
    for (auto& t : b.tools) k["tools"].push_back(toJson(t));
    j["bars"].push_back(k);
  }
  for (auto& g : groups)
    j["groups"].push_back({{"bars", g.bars}, {"open", g.open}, {"edge", kEdges[int(g.edge)]}, {"x", g.pos.x}, {"y", g.pos.y}, {"w", g.size.x}, {"h", g.size.y}});
  return j.dump(1, ' ', false, json::error_handler_t::replace);
}

bool BarLayout::read(const std::string& text, const BarLayout& standard) {
  try {
    const json j = json::parse(text);
    BarLayout l = standard;
    l.groups.clear();
    l.locked = j.value("locked", false);
    l.follow = j.value("follow", true);
    l.button = std::clamp(j.value("button", 32.f), 20.f, 64.f);
    l.side = std::clamp(j.value("side", kSideUsual), 40.f, 260.f);
    l.wrap = std::clamp(j.value("wrap", 268.f), 220.f, 460.f);
    for (auto& k : j.at("bars")) {
      Toolbar b;
      b.name = k.at("name").get<std::string>();
      b.own = true;
      if (b.name.empty()) continue;
      for (auto& t : k.at("tools")) b.tools.push_back(toTool(t));
      auto at = std::find_if(l.bars.begin(), l.bars.end(), [&](auto& o) { return o.name == b.name; });
      if (at == l.bars.end()) l.bars.push_back(std::move(b));
      else *at = std::move(b);
    }
    std::set<std::string> used;
    for (auto& k : j.at("groups")) {
      BarGroup g;
      for (auto& n : k.at("bars")) {
        const std::string s = n.get<std::string>();
        if (std::any_of(l.bars.begin(), l.bars.end(), [&](auto& b) { return b.name == s; }) && used.insert(s).second) g.bars.push_back(s);
      }
      g.open = k.value("open", 0);
      const std::string e = k.value("edge", "top");
      for (int i = 0; i < 5; ++i) if (e == kEdges[i]) g.edge = Edge(i);
      auto num = [&](const char* n) { const float v = k.value(n, 0.f); return std::isfinite(v) ? std::clamp(v, -2e4f, 2e4f) : 0.f; };
      g.pos = {num("x"), num("y")}, g.size = {num("w"), num("h")};
      l.groups.push_back(std::move(g));
    }
    // A toolbar that a later version of Akriti brought shows; one the user hid stays hidden.
    std::set<std::string> known;
    for (auto& n : j.at("known")) known.insert(n.get<std::string>());
    l.tidy();
    for (auto& b : standard.bars) if (!known.count(b.name) && !l.shown(b.name) && !isSideSet(b.name)) {
      std::vector<int> open;
      for (auto& g : l.groups) open.push_back(g.open);
      l.open(b.name);
      for (std::size_t i = 0; i < open.size(); ++i) l.groups[i].open = open[i];
    }
    l.picked = j.value("picked", "");
    if (l.picked.empty())
      for (auto& g : l.groups)
        if (g.edge == Edge::Top) { l.picked = g.current(); break; }
    *this = std::move(l);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace ak::app
