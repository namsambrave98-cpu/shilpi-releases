// The frame round the views on the Model screen, arranged as Rhino's documentation describes
// its window: menus, command line, toolbar tabs, tools on the left with flyouts, viewports
// with title menus and tabs, panels on the right, object snaps and a status bar. The icons
// are Akriti's own (icons3d.cpp).
//
// To add a tool: put its command in a toolbar or flyout below. To add a panel: add a tab in
// sidePanel(). Labels and tooltips come from the command's own help.
#include "app.hpp"
#include "ai_screen.hpp"
#include "icons3d.hpp"
#include "layers_panel.hpp"
#include "materials_panel.hpp"
#include "layout_view.hpp"

#include <akriti/geometry.hpp>
#include <akriti/history.hpp>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace ak::app {

namespace {

constexpr ImGuiWindowFlags kPane = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav;

// A button runs `left`; a right click runs `right` when there is one.
struct ToolButton {
  const char* left;
  const char* right = nullptr;
};
struct ToolTab {
  const char* name;
  std::vector<ToolButton> tools;  // "|" leaves a gap
};

const std::vector<ToolTab>& modelTabs() {
  static const std::vector<ToolTab> t = {
      {"Standard",
       {{"New"}, {"Open", "Import"}, {"Save", "SaveAs"}, {"Print"}, {"Export"}, {"|"}, {"Cut"}, {"CopyToClipboard"}, {"Paste"},
        {"Undo", "Redo"}, {"|"}, {"Pan"}, {"RotateView"}, {"Zoom Window", "Zoom Target"}, {"Zoom Extents", "Zoom All"},
        {"Zoom Selected"}, {"UndoView", "RedoView"}, {"4View", "MaxViewport"}, {"SetView Right", "SetView Perspective"},
        {"NamedView"}, {"CPlaneOrigin", "CPlane View"}, {"|"}, {"SelAll", "SelNone"}, {"Hide", "Show"}, {"Lock", "Unlock"},
        {"Layer"}, {"Properties"}, {"|"}, {"SetDisplayMode Wireframe"}, {"SetDisplayMode Shaded"}, {"SetDisplayMode Rendered"},
        {"SetDisplayMode Ghosted"}, {"|"}, {"PointsOn", "PointsOff"}, {"Dim"}, {"Distance"}, {"Gumball"}, {"Grasshopper"},
        {"Help"}}},
      {"CPlanes",
       {{"CPlaneOrigin"}, {"CPlaneElevation"}, {"CPlaneObject"}, {"CPlane3Pt"}, {"CPlane View"}, {"CPlane"}, {"|"},
        {"CopyCPlaneToAll"}, {"Plan"}, {"|"}, {"Grid"}, {"SetSnap", "Snap"}}},
      {"Set View",
       {{"Pan"}, {"RotateView"}, {"Zoom Window"}, {"Zoom Extents"}, {"Zoom Selected"}, {"UndoView", "RedoView"}, {"|"},
        {"SetView Top"}, {"SetView Bottom"}, {"SetView Front"}, {"SetView Back"}, {"SetView Left"}, {"SetView Right"},
        {"SetView Perspective"}, {"Isometric"}, {"Plan"}, {"|"}, {"Parallel", "Perspective"}, {"ZoomLens"}, {"Camera"},
        {"NamedView"}, {"MoveTargetToObjects"}}},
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
        {"CopyCPlaneToAll"}, {"NamedView"}, {"|"}, {"Layout", "Layouts"}, {"Detail"}, {"DetailScale"}, {"DetailLock", "DetailUnlock"},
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
       {{"Mesh", "MeshToNURB"}, {"MeshBox"}, {"MeshSphere", "MeshEllipsoid"}, {"MeshCylinder"}, {"MeshCone", "MeshTruncatedCone"}, {"MeshTorus"}, {"MeshPlane", "3DFace"},
        {"MeshPolyline", "PlanarMesh"}, {"MeshPatch", "MeshFromPoints"}, {"|"}, {"MeshBooleanUnion"}, {"MeshBooleanDifference"}, {"MeshBooleanIntersection"},
        {"MeshBooleanSplit"}, {"MeshSplit", "SplitMeshWithCurve"}, {"MeshTrim"}, {"OffsetMesh"}, {"ExtrudeMesh"}, {"|"}, {"MeshRepair", "Check"},
        {"FillMeshHole", "FillMeshHoles"}, {"MatchMeshEdge"}, {"UnifyMeshNormals", "Flip"}, {"Weld", "WeldEdge"}, {"Unweld", "UnweldEdge"}, {"|"}, {"ReduceMesh"},
        {"TriangulateMesh", "QuadrangulateMesh"}, {"SwapMeshEdge"}, {"SplitMeshEdge"}, {"CollapseMeshEdge", "CollapseMeshFace"}, {"ExtractMeshFaces", "DeleteMeshFaces"},
        {"ExtractConnectedMeshFaces"}, {"MeshOutline"}, {"PolygonCount"}}},
      {"SubD Tools",
       {{"SubDBox"}, {"SubDSphere", "SubDEllipsoid"}, {"SubDCylinder"}, {"SubDCone", "SubDTruncatedCone"}, {"SubDTorus"}, {"SubDPlane"}, {"|"},
        {"SubDLoft"}, {"SubDSweep1", "SubDSweep2"}, {"MultiPipe"}, {"ToSubD", "ToNURBS"}, {"QuadRemesh"}, {"|"},
        {"ExtrudeSubD"}, {"Inset"}, {"Bevel"}, {"InsertEdge", "SubDExpandEdges"}, {"InsertPoint"}, {"SubDivide"}, {"Slide"}, {"Bridge"}, {"Fill"}, {"Stitch"}, {"DeleteFaces"}, {"|"},
        {"Crease", "RemoveCrease"}, {"SubDDisplayToggle"}, {"Reflect", "RemoveSymmetry"}, {"OffsetSubD"}, {"RepairSubD"}, {"|"},
        {"SelEdgeLoop", "SelEdgeRing"}, {"SelFaceLoop", "SelFacesToBoundary"}, {"SelSubD"}, {"SubDFaceEdgeVertexToggle"}, {"PointsOn", "PointsOff"}}},
      {"Render Tools",
       {{"Render", "RenderPreview"}, {"RenderWindow", "RenderInWindow"}, {"RenderArctic"}, {"SetDisplayMode Rendered", "SetDisplayMode Shaded"}, {"|"},
        {"PointLight"}, {"Spotlight", "EditLightByLooking"}, {"LinearLight"}, {"RectangularLight"}, {"DirectionalLight"}, {"Lights", "SelLight"}, {"Sun"}, {"Environments"}, {"GroundPlane"}, {"RenderSettings"}, {"PlayAnimation", "RecordAnimation"}, {"|"}, {"Materials", "Libraries"}, {"AssignMaterial", "MaterialByLayer"},
        {"AssignMaterialToFaces", "RemoveFaceMaterials"}, {"AssignMaterialToLayer"}, {"AssignTexture"}, {"SelMaterialName", "SelRenderColor"},
        {"|"}, {"ApplyPlanarMapping"}, {"ApplyBoxMapping"}, {"ApplyCylindricalMapping"}, {"ApplySphericalMapping"},
        {"ApplySurfaceMapping", "ApplyCustomMapping"}, {"Unwrap", "PackTextures"}, {"UVEditor"}, {"MappingWidget", "MappingWidgetOff"},
        {"GrainDirection", "ApplyOcsMapping"}, {"MatchMapping"}, {"RemoveMappingChannel"}, {"|"}, {"ViewCaptureToFile"}}},
      {"Drafting",
       {{"Dim"}, {"DimAligned"}, {"DimRotated"}, {"DimAngle"}, {"DimRadius"}, {"DimDiameter"}, {"DimOrdinate"}, {"Centermark"},
        {"DimCurveLength"}, {"DimArea"}, {"DimVolume"}, {"DimCreaseAngle"}, {"|"}, {"Text", "SetText"}, {"Leader"}, {"Table"},
        {"Dot", "ConvertDots"}, {"TextObject"}, {"FindText"}, {"|"}, {"Hatch", "HatchEdit"}, {"HatchBase"}, {"HatchBoundary"}, {"RevCloud"},
        {"Arrowhead"}, {"|"}, {"AnnotationStyles"}, {"MatchAnnotation"}, {"DimMoveText", "DimRecenterText"},
        {"DimRemoveOverrides", "SelDimOverride"}, {"|"}, {"Make2D"}, {"Section"}, {"SectionZ"}, {"FlatProfile"}, {"ProjectToCPlane"},
        {"|"}, {"Layout"}, {"Detail"}, {"Print"}}},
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
       {{"Wall"}, {"Slab"}, {"Column"}, {"ExtrudeCrv"}, {"SectionZ"}, {"SplitByPlane"}, {"|"}, {"AddLevel"},
        {"CurrentLevel"}, {"|"}, {"IfcClass"}, {"Level"}, {"Material"}, {"SetUserText"}, {"|"}, {"Schedule"}, {"Volume"},
        {"Area"}, {"ExportIFC"}}}};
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
      {{"Circle"}, {}},
      {{"Ellipse"}, {}},
      {{"Arc"}, {{"Arc"}, {"ArcBlend"}}},
      {{"Rectangle"}, {}},
      {{"Polygon"}, {}},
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

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

// "ExtrudeCrvToPoint" to "Extrude crv to point", for menus.
std::string spaced(const std::string& name) {
  std::string out;
  for (std::size_t i = 0; i < name.size(); ++i) {
    char c = name[i];
    bool up = std::isupper((unsigned char)c) != 0;
    if (i && up && !std::isupper((unsigned char)name[i - 1]) && name[i - 1] != ' ') out += ' ';
    out += i && up && !(i + 1 < name.size() && std::isupper((unsigned char)name[i + 1])) ? char(std::tolower((unsigned char)c)) : c;
  }
  return out;
}

ImU32 themed(ImGuiCol c) { return ImGui::GetColorU32(c); }

}  // namespace

// ---- look ---------------------------------------------------------------------------------------

void App::applyTheme(bool light) {
  static const ImGuiStyle dark = ImGui::GetStyle();  // as set up at the start
  ImGuiStyle& st = ImGui::GetStyle();
  std::copy(std::begin(dark.Colors), std::end(dark.Colors), std::begin(st.Colors));
  if (!light) return;
  ImVec4* c = st.Colors;
  const ImVec4 accent{0.85f, 0.45f, 0.10f, 1};
  auto with = [](ImVec4 v, float a) { return ImVec4(v.x, v.y, v.z, a); };
  c[ImGuiCol_Text] = {0.10f, 0.10f, 0.11f, 1};
  c[ImGuiCol_TextDisabled] = {0.45f, 0.46f, 0.48f, 1};
  c[ImGuiCol_WindowBg] = {0.925f, 0.930f, 0.935f, 1};
  c[ImGuiCol_ChildBg] = {0.965f, 0.968f, 0.970f, 1};
  c[ImGuiCol_PopupBg] = {0.985f, 0.985f, 0.985f, 1};
  c[ImGuiCol_Border] = {0.72f, 0.73f, 0.75f, 1};
  c[ImGuiCol_FrameBg] = {1, 1, 1, 1};
  c[ImGuiCol_FrameBgHovered] = {0.97f, 0.93f, 0.89f, 1};
  c[ImGuiCol_FrameBgActive] = {0.97f, 0.89f, 0.81f, 1};
  c[ImGuiCol_TitleBg] = {0.86f, 0.87f, 0.88f, 1};
  c[ImGuiCol_TitleBgActive] = {0.80f, 0.81f, 0.83f, 1};
  c[ImGuiCol_TitleBgCollapsed] = {0.86f, 0.87f, 0.88f, 1};
  c[ImGuiCol_MenuBarBg] = {0.955f, 0.957f, 0.960f, 1};
  c[ImGuiCol_ScrollbarBg] = {0.93f, 0.93f, 0.94f, 1};
  c[ImGuiCol_ScrollbarGrab] = {0.75f, 0.76f, 0.78f, 1};
  c[ImGuiCol_ScrollbarGrabHovered] = {0.65f, 0.66f, 0.68f, 1};
  c[ImGuiCol_ScrollbarGrabActive] = {0.55f, 0.56f, 0.58f, 1};
  c[ImGuiCol_CheckMark] = accent;
  c[ImGuiCol_CheckboxSelectedBg] = {1, 1, 1, 1};
  c[ImGuiCol_SliderGrab] = accent;
  c[ImGuiCol_Button] = {0.86f, 0.87f, 0.88f, 1};
  c[ImGuiCol_ButtonHovered] = with(accent, 0.35f);
  c[ImGuiCol_ButtonActive] = with(accent, 0.60f);
  c[ImGuiCol_Header] = with(accent, 0.25f);
  c[ImGuiCol_HeaderHovered] = with(accent, 0.35f);
  c[ImGuiCol_HeaderActive] = with(accent, 0.50f);
  c[ImGuiCol_Separator] = {0.78f, 0.79f, 0.80f, 1};
  c[ImGuiCol_Tab] = {0.88f, 0.89f, 0.90f, 1};
  c[ImGuiCol_TabSelected] = {0.99f, 0.99f, 0.99f, 1};
  c[ImGuiCol_TabHovered] = with(accent, 0.35f);
  c[ImGuiCol_TableHeaderBg] = {0.88f, 0.89f, 0.90f, 1};
  c[ImGuiCol_TableBorderStrong] = {0.76f, 0.77f, 0.79f, 1};
  c[ImGuiCol_TableBorderLight] = {0.84f, 0.85f, 0.86f, 1};
  c[ImGuiCol_TableRowBg] = {1, 1, 1, 0};
  c[ImGuiCol_TableRowBgAlt] = {0, 0, 0, 0.03f};
  c[ImGuiCol_TextSelectedBg] = with(accent, 0.35f);
}

std::string App::shortcutFor(const std::string& command) {
  for (auto& s : shortcuts())
    if (lower(s.command) == lower(command)) return s.chord;
  return "";
}

// ---- menus --------------------------------------------------------------------------------------

// A menu line that runs a command, with its key shown.
bool App::menuCommand(const char* label, const char* command, bool on, bool enabled) {
  if (!ImGui::MenuItem(label, shortcutFor(command).c_str(), on, enabled)) return false;
  runShortcut(command);
  return true;
}

void App::menuBar() {
  if (!menus_) return;
  if (!ImGui::BeginMainMenuBar()) return;
  // Lists of commands; "Name>" opens a submenu that "<" closes, "-" draws a line.
  auto list = [&](std::initializer_list<const char*> items) {
    int depth = 0, hiddenAt = -1;
    for (const char* i : items) {
      std::string s = i;
      if (s == "<") {
        if (hiddenAt == depth) hiddenAt = -1;
        else if (hiddenAt < 0) ImGui::EndMenu();
        --depth;
      } else if (s.back() == '>') {
        ++depth;
        if (hiddenAt < 0 && !ImGui::BeginMenu(s.substr(0, s.size() - 1).c_str())) hiddenAt = depth;
      } else if (hiddenAt >= 0) {
        continue;
      } else if (s == "-") {
        ImGui::Separator();
      } else {
        std::string shown = spaced(s);
        // "Label=Command" where the command's name says too little.
        if (auto e = s.find('='); e != std::string::npos) shown = s.substr(0, e), s = s.substr(e + 1);
        menuCommand((shown + "##" + s).c_str(), s.c_str());
      }
    }
  };
  if (ImGui::BeginMenu("File")) {
    list({"New", "Open", "-", "Save", "Save as...=SaveAs", "Save the next number=IncrementalSave", "Save a copy...=SaveACopy", "Save as template=SaveAsTemplate", "Revert", "Notes", "-", "Import...=Import"});
    if (ImGui::MenuItem("Export selected...", nullptr, false, !doc_.selection().empty())) exportDialog(true);
    if (ImGui::MenuItem("Export all...")) exportDialog(false);
    list({"Export IFC=ExportIFC", "Export PDF=ExportPDF", "-", "Document properties=DocumentProperties", "-"});
    if (ImGui::MenuItem("Print...", "Ctrl+P")) layoutsUi_->command("Print");
    ImGui::Separator();
    menuCommand("Exit", "Exit");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    menuCommand(("Undo " + doc_.undoLabel() + "##u").c_str(), "Undo", false, doc_.canUndo());
    menuCommand(("Redo " + doc_.redoLabel() + "##r").c_str(), "Redo", false, doc_.canRedo());
    ImGui::Separator();
    const bool sel = !doc_.selection().empty();
    menuCommand("Cut", "Cut", false, sel);
    menuCommand("Copy", "CopyToClipboard", false, sel);
    menuCommand("Paste", "Paste", false, !clipboard_.empty());
    menuCommand("Delete", "Delete", false, sel);
    ImGui::Separator();
    list({"Select objects>", "All objects=SelAll", "None=SelNone", "Invert", "Previous selection=SelPrev",
          "Last created=SelLast", "-", "Points=SelPt", "Curves=SelCrv", "Open curves=SelOpenCrv", "Closed curves=SelClosedCrv",
          "Surfaces=SelSrf", "Polysurfaces=SelPolysrf", "Text=SelText", "Dimensions=SelDim", "Duplicates=SelDup", "-",
          "By layer=SelLayer", "By colour=SelColor", "By material=SelMaterialName", "By name=SelName", "By group=SelGroup", "Chain of curves=SelChain",
          "Boundary=SelBoundary", "By linetype=SelLinetype", "With history=SelObjectsWithHistory", "-", "Lasso", "Circle=SelCircular", "Fence=SelFence", "Brush=SelBrush", "Inside a pipe=SelVolumePipe", "-", "Saved selections=NamedSelections", "<", "Control points>", "Control points on=PointsOn", "Edit points on=EditPtOn", "Corners of solids on=SolidPtOn", "Control points off=PointsOff", "-",
          "InsertKnot", "RemoveKnot", "RemoveMultiKnot", "InsertKink", "InsertControlPoint",
          "RemoveControlPoint", "InsertEditPoint", "Edit weight=Weight", "MoveUVN", "Move seam=CrvSeam", "Move surface seam=SrfSeam", "<", "Visibility>", "Hide",
          "Show", "ShowSelected", "HideSwap", "-", "Lock", "Unlock", "UnlockSelected", "LockSwap", "-", "Isolate", "Unisolate",
          "<", "Groups>", "Group", "Ungroup", "UngroupAll", "AddToGroup", "RemoveFromGroup", "SetGroupName", "<", "Blocks>", "Make block=Block", "Insert", "Block manager=BlockManager", "-", "Edit in place=BlockEdit", "ReplaceBlock", "AddObjectsToBlock", "CreateUniqueBlock",
          "Reset scale=BlockResetScale", "ExplodeBlock", "UpdateLinkedBlocks", "-", "Text to attribute=ConvertTextToBlockAttribute", "Add missing attributes=AddMissingBlockAttributeKeys", "-", "Select blocks=SelBlockInstance", "Select by name=SelBlockInstanceNamed", "Select mirrored=SelMirroredBlocks", "-", "Purge", "<", "Layers>",
          "Layers window=Layer", "Layer states=LayerStateManager", "OneLayerOn", "OneLayerOff", "LayerBook", "MatchLayer", "Change object layer=ChangeLayer", "CopyToLayer", "<",
          "-", "Join", "Explode", "Trim", "Split", "Rebuild", "ChangeDegree", "-", "Draw order>", "Bring to front=BringToFront", "Bring forward=BringForward", "Send backward=SendBackward", "Send to back=SendToBack", "Clear draw order=ClearDrawOrder", "<", "Undo selected only=UndoSelected", "Match properties=MatchProperties",
          "Object properties=Properties"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    list({"Pan", "Rotate=RotateView", "Zoom>", "Window=Zoom Window", "Extents=Zoom Extents", "Extents, all views=Zoom All",
          "Selected=Zoom Selected", "Target=Zoom Target", "In=Zoom In", "Out=Zoom Out", "Lens length=ZoomLens", "<", "-",
          "Set view>", "Top=SetView Top", "Bottom=SetView Bottom", "Left=SetView Left", "Right=SetView Right",
          "Front=SetView Front", "Back=SetView Back", "Perspective=SetView Perspective", "-", "Isometric", "Plan", "-",
          "Named views=NamedView", "Snapshots", "Named positions=NamedPosition", "Tilt=TiltView", "Walk with the arrow keys=WalkAbout", "Turntable", "Undo view change=UndoView", "Redo view change=RedoView", "<", "Set CPlane>",
          "Origin=CPlaneOrigin", "Elevation=CPlaneElevation", "To object=CPlaneObject", "3 points=CPlane3Pt",
          "From view=CPlane View", "Same in all views=CopyCPlaneToAll", "-", "Named construction planes=NamedCPlane", "Moves with an object=MPlane", "Follows the selection=AutoAlignCPlane", "<", "Guides>", "Add guide=AddGuide", "Remove guide=RemoveGuide", "SmartTrack", "<", "Viewport layout>", "4 viewports=4View", "3 viewports=3View", "Split top and bottom=SplitViewportHorizontal", "Split side by side=SplitViewportVertical", "New viewport=NewViewport", "New viewport window=NewFloatingViewport", "Into its own window or back=ToggleFloatingViewport", "Close viewport=CloseViewport", "-",
          "Maximise or restore=MaxViewport", "Next=NextViewport", "Lock this view=LockViewport",
          "Line up parallel views=SynchronizeViews", "Swap two views=SwapView", "<", "Picture behind the view>", "Place=BackgroundBitmap", "Turn the camera to it=PerspectiveMatch", "Take it away=BackgroundBitmap Remove", "<", "Clipping>", "ClippingPlane", "Look at a section=ViewClippingSections", "Extract sections=ExtractClippingSections", "Extract slices=ExtractClippingSlices", "Section drawings=ClippingDrawings", "Update section drawings=UpdateClippingDrawings", "<", "Object display mode=SetObjectDisplayMode", "Picture", "Capture to file=ViewCaptureToFile", "Capture to clipboard=ViewCaptureToClipboard", "Picture of the window=ScreenCaptureToFile", "Viewport properties=ViewportProperties", "-"});
    auto& o = views_[activeView_].opt;
    auto mode = [&](const char* label, const char* cmd, bool on) { menuCommand(label, cmd, on); };
    mode("Wireframe", "SetDisplayMode Wireframe", !o.shaded && !o.rendered);
    mode("Shaded", "SetDisplayMode Shaded", o.shaded && !o.rendered && !o.xray);
    mode("Rendered", "SetDisplayMode Rendered", o.rendered);
    mode("Ghosted", "SetDisplayMode Ghosted", o.shaded && !o.rendered && o.xray);
    ImGui::MenuItem("Edges", nullptr, &o.edges);
    if (ImGui::MenuItem("Print display (print colours and widths)", nullptr, printDisplay_)) runCommandLine("PrintDisplay");
    if (ImGui::MenuItem("Linetypes", nullptr, linetypeDisplay_)) runCommandLine("LinetypeDisplay");
    ImGui::Separator();
    menuCommand("Grid", "Grid", o.grid);
    menuCommand("Crosshair", "Crosshair", crosshair_);
    menuCommand("Gumball", "Gumball", gumballOn_);
    menuCommand("Camera", "Camera", showCamera_);
    if (ImGui::MenuItem("Light theme", nullptr, &lightTheme_)) applyTheme(lightTheme_), savePrefs();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Curve")) {
    list({"Point object>", "Single point=Point", "Multiple points=Points", "Point grid=PointGrid",
          "Closest point=ClosestPt", "Divide curve=Divide", "<", "Line>", "Single line=Line", "Line segments=Lines",
          "Through points=LineThroughPt", "<", "Polyline", "Free-form>", "Sketch", "Control points=Curve", "Interpolate points=InterpCrv",
          "On surface=InterpCrvOnSrf", "Through points=CurveThroughPt", "Helix", "Spiral", "Conic", "Parabola", "Hyperbola",
          "Catenary", "Handle curve=HandleCurve", "Shortest path on surface=ShortPath", "<", "Circle", "Arc", "Ellipse", "Rectangle", "Polygon", "-", "Extend curve=Extend",
          "Fillet curves=Fillet", "Fillet corners=FilletCorners", "Chamfer curves=Chamfer", "Connect", "Offset>", "Offset curve=Offset", "Offset several=OffsetMultiple",
          "Offset on surface=OffsetCrvOnSrf", "Offset off surface=OffsetNormal", "Ribbon offset=RibbonOffset", "<", "Tween curves=TweenCurves", "Cross-section profiles=CSec", "From 2 views=Crv2View", "Blend curves=BlendCrv", "Arc blend=ArcBlend", "-", "Curve from objects>",
          "Project", "Pull to surface=Pull", "Duplicate edge=DupEdge", "Duplicate border=DupBorder",
          "Duplicate face border=DupFaceBorder", "Extract isocurve=ExtractIsocurve", "Intersection=Intersect", "Contour",
          "Section", "Silhouette", "Make 2-D drawing=Make2D", "Create UV curves=CreateUVCrv", "Apply UV curves=ApplyCrv", "<",
          "Curve edit tools>", "Continue curve=ContinueCurve", "Continue through points=ContinueInterpCrv", "Insert line=InsertLineIntoCrv", "Merge=MergeCrv", "Soft edit=SoftEditCrv", "Convert to lines or arcs=Convert", "Change radius=ModifyRadius", "Regions=CreateRegions", "-", "Rebuild", "Fit to tolerance=FitCrv", "Fair", "Simplify=SimplifyCrv", "Change degree=ChangeDegree",
          "Make uniform=MakeUniform", "Close curve=CloseCrv", "Sub-curve=SubCrv", "Match direction=MatchCrvDir", "Match end=Match", "End bulge=EndBulge",
          "Curve Boolean=CurveBoolean", "Planar union=PlanarUnion", "Planar difference=PlanarDifference",
          "Planar intersection=PlanarIntersection", "Convert to Beziers=ConvertToBeziers", "<"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Surface")) {
    list({"Plane", "Corner points=SrfPt", "Point grid=SrfPtGrid", "Edge curves=EdgeSrf", "Planar curves=PlanarSrf",
          "Extrude curve>", "Straight=ExtrudeCrv", "Along curve=ExtrudeCrvAlongCrv", "To point=ExtrudeCrvToPoint",
          "Tapered=ExtrudeCrvTapered", "Ribbon", "Normal to surface=Fin", "<", "Loft", "Sweep 1 rail=Sweep1",
          "Sweep 2 rails=Sweep2", "Curve network=NetworkSrf", "Revolve", "Rail revolve=RailRevolve", "Patch", "Drape",
          "Heightfield", "Developable loft=DevLoft", "Cut plane=CutPlane", "-", "Extend surface=ExtendSrf", "Fillet surfaces=FilletSrf",
          "Chamfer surfaces=ChamferSrf", "Variable fillet, chamfer, blend>", "Fillet=VariableFilletSrf", "Chamfer=VariableChamferSrf", "Blend=VariableBlendSrf", "Offset=VariableOffsetSrf", "<", "Tween surfaces=TweenSurfaces", "Offset surface=OffsetSrf", "Blend surface=BlendSrf", "Match=MatchSrf",
          "Merge=MergeSrf", "Connect=ConnectSrf", "-", "Unroll developable=UnrollSrf", "Squish", "Smash", "-",
          "Surface edit tools>", "Rebuild", "Rebuild U and V=RebuildUV", "Refit to tolerance=FitSrf",
          "Change degree=ChangeDegree", "Untrim", "Untrim all=UntrimAll", "Untrim border=UntrimBorder", "Shrink trimmed=ShrinkTrimmedSrf", "Convert to single spans=ConvertToSingleSpans", "Soft edit=SoftEditSrf",
          "Split edge=SplitEdge", "Merge edge=MergeEdge", "Join 2 naked edges=JoinEdge", "Unjoin edge=UnjoinEdge", "Rebuild edges=RebuildEdges",
          "Make periodic=MakePeriodic", "Make non-periodic=MakeNonPeriodic", "Reparameterize", "Flip", "<"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Solid")) {
    list({"Box", "Sphere", "Ellipsoid", "Paraboloid", "Cone", "Truncated cone=TruncatedCone", "Pyramid",
          "Truncated pyramid=TruncatedPyramid", "Cylinder", "Tube", "Torus", "Pipe", "-", "Extrude planar curve>",
          "Straight=ExtrudeCrv", "Along curve=ExtrudeCrvAlongCrv", "To point=ExtrudeCrvToPoint", "Tapered=ExtrudeCrvTapered", "<",
          "Extrude surface>", "Straight=ExtrudeSrf", "Along curve=ExtrudeSrfAlongCrv", "To point=ExtrudeSrfToPoint",
          "Tapered=ExtrudeSrfTapered", "<", "-", "Union=BooleanUnion", "Difference=BooleanDifference",
          "Intersection=BooleanIntersection", "Boolean split=BooleanSplit", "Boolean two objects=Boolean2Objects",
          "Create solid=CreateSolid", "-", "Fillet edge>", "Fillet edge=FilletEdge", "Blend edge=BlendEdge",
          "Chamfer edge=ChamferEdge", "<", "Cap planar holes=Cap", "Shell", "Extract surface=ExtractSrf", "Move face=MoveFace", "Move edge=MoveEdge", "Push and pull=PushPull", "Boss", "Rib", "Wire cut=WireCut",
          "Solid edit tools>", "Round hole=RoundHole", "Make hole=MakeHole", "Place hole=PlaceHole",
          "Revolved hole=RevolvedHole", "Move hole=MoveHole", "Copy hole=CopyHole", "Rotate hole=RotateHole",
          "Mirror hole=MirrorHole", "Array hole=ArrayHole", "Array hole polar=ArrayHolePolar", "Delete holes=UntrimHoles", "-", "Merge two coplanar faces=MergeCoplanarFace", "Merge all coplanar faces=MergeAllCoplanarFaces", "<"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("SubD")) {
    list({"SubD primitives>", "Box=SubDBox", "Sphere=SubDSphere", "Ellipsoid=SubDEllipsoid", "Cylinder=SubDCylinder", "Cone=SubDCone", "Truncated cone=SubDTruncatedCone", "Torus=SubDTorus", "Plane=SubDPlane", "<",
          "Loft=SubDLoft", "Sweep 1 rail=SubDSweep1", "Sweep 2 rails=SubDSweep2", "Multipipe=MultiPipe", "-", "Convert to SubD=ToSubD", "Convert to NURBS=ToNURBS", "Quad remesh=QuadRemesh", "SubD from mesh=AutomaticSubDFromMesh", "-",
          "Faces>", "Extrude=ExtrudeSubD", "Inset", "Subdivide=SubDivide", "Bridge", "Fill", "Insert point=InsertPoint", "Delete faces=DeleteFaces", "<",
          "Edges>", "Crease", "Remove crease=RemoveCrease", "Crease on or off=SubDCrease", "-", "Bevel", "Insert edge=InsertEdge", "Expand edges=SubDExpandEdges", "Slide", "Spin edge=SubDSpinEdge", "Stitch", "<",
          "Whole object>", "Offset=OffsetSubD", "Symmetry=Reflect", "Remove symmetry=RemoveSymmetry", "Repair=RepairSubD", "Divide along creases=DivideAlongCreases", "Smooth or flat display=SubDDisplayToggle", "<",
          "Curves for SubD>", "Make friendly=MakeSubDFriendly", "Undo friendly=SubDUnfriend", "Select friendly=SelSubDFriendlyCrv", "<", "-",
          "Select>", "Edge loop=SelEdgeLoop", "Edge ring=SelEdgeRing", "Face loop=SelFaceLoop", "Faces to boundary=SelFacesToBoundary", "Sharp, smooth or open edges=SelSubDEdges", "-", "All SubD=SelSubD", "Open SubD=SelOpenSubD", "Closed SubD=SelClosedSubD", "-", "Faces, edges, points or all=SubDFaceEdgeVertexToggle", "<",
          "Snap to SubD=SnapToSubDObject"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Mesh")) {
    list({"From surface or solid=Mesh", "Mesh primitives>", "Box=MeshBox", "Sphere=MeshSphere", "Ellipsoid=MeshEllipsoid", "Cylinder=MeshCylinder",
          "Cone=MeshCone", "Truncated cone=MeshTruncatedCone", "Torus=MeshTorus", "Plane=MeshPlane", "3-D face=3DFace", "<", "From closed polyline=MeshPolyline",
          "From planar curves=PlanarMesh", "From points=MeshFromPoints", "From lines=MeshFromLines", "Patch=MeshPatch", "-", "Mesh boolean>",
          "Union=MeshBooleanUnion", "Difference=MeshBooleanDifference", "Intersection=MeshBooleanIntersection", "Boolean split=MeshBooleanSplit", "<",
          "Mesh edit tools>", "Split=MeshSplit", "Trim=MeshTrim", "Split with curve=SplitMeshWithCurve", "Split disjoint=SplitDisjointMesh", "Join", "Offset=OffsetMesh",
          "Extrude faces=ExtrudeMesh", "Reduce=ReduceMesh", "Subdivide=SubdivideMesh", "-", "Triangulate=TriangulateMesh", "Triangulate non-planar quads=TriangulateNonPlanarQuads",
          "Quadrangulate=QuadrangulateMesh", "Add ngons=AddNgonsToMesh", "Delete ngons=DeleteMeshNgons", "-", "Collapse edge=CollapseMeshEdge", "Collapse face=CollapseMeshFace",
          "Collapse vertex=CollapseMeshVertex", "Split edge=SplitMeshEdge", "Swap edge=SwapMeshEdge", "Merge 2 faces=Merge2MeshFaces", "Delete faces=DeleteMeshFaces", "<",
          "Weld>", "Weld", "Weld edge=WeldEdge", "Weld vertices=WeldVertices", "-", "Unweld", "Unweld edge=UnweldEdge", "Unweld vertex=UnweldVertex", "<",
          "Mesh repair tools>", "Mesh repair=MeshRepair", "Check", "Fill hole=FillMeshHole", "Fill holes=FillMeshHoles", "Fill one face=PatchSingleFace", "Align vertices=AlignVertices", "Shrink wrap=ShrinkWrap", "Fill one face=PatchSingleFace", "Align vertices=AlignVertices", "Shrink wrap=ShrinkWrap", "Match mesh edge=MatchMeshEdge",
          "Unify normals=UnifyMeshNormals", "Flip normals=Flip", "Rebuild normals=RebuildMeshNormals", "Rebuild mesh=RebuildMesh", "Cull degenerate faces=CullDegenerateMeshFaces", "<",
          "Extract from mesh>", "Faces=ExtractMeshFaces", "Faces by area=ExtractMeshFacesByArea", "Faces by aspect ratio=ExtractMeshFacesByAspectRatio",
          "Faces by edge length=ExtractMeshFacesByEdgeLength", "Faces by draft angle=ExtractMeshFacesByDraftAngle", "Connected faces=ExtractConnectedMeshFaces",
          "Mesh part=ExtractMeshPart", "Duplicate faces=ExtractDuplicateMeshFaces", "Non-manifold edges=ExtractNonManifoldMeshEdges", "Edges=ExtractMeshEdges",
          "Duplicate edge=DupMeshEdge", "Duplicate hole boundary=DupMeshHoleBoundary", "Outline=MeshOutline", "<", "Intersect meshes=MeshIntersect",
          "Self-intersection=MeshSelfIntersect", "-", "Mesh to NURB=MeshToNURB", "Render mesh=ExtractRenderMesh", "Polygon count=PolygonCount", "Point cloud=PointCloud"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Transform")) {
    list({"Move", "Copy", "Rotate", "Rotate 3-D=Rotate3D", "Scale>", "Scale 3-D=Scale", "Scale 2-D=Scale2D", "Scale 1-D=Scale1D",
          "Non-uniform=ScaleNU", "By plane=ScaleByPlane", "<", "Mirror", "Orient>", "2 points=Orient", "3 points=Orient3Pt", "On surface=OrientOnSrf", "On curve=OrientOnCrv", "Curve to edge=OrientCrvToEdge", "To another CPlane=RemapCPlane", "<",
          "Array>", "Rectangular=Array", "Linear=ArrayLinear", "Polar=ArrayPolar", "Along curve=ArrayCrv", "Along surface=ArraySrf", "Along curve on surface=ArrayCrvOnSrf", "<", "-", "Align", "Distribute",
          "Set points=SetPt", "Project to CPlane=ProjectToCPlane", "Box edit=BoxEdit", "-", "Twist", "Bend", "Taper", "Shear", "Stretch", "Cage editing>", "Cage", "Bend with a cage=CageEdit", "Let go=ReleaseFromCage", "Originals=ExtractOriginalCaptives", "-", "Select captives=SelCaptives", "Select controls=SelControls", "<", "Symmetry",
          "Soft move=SoftMove", "Soft move, turn or scale=SoftTransform", "Maelstrom", "Flow along curve=Flow", "Flow along surface=FlowAlongSrf", "Splop", "Smooth"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Dimension")) {
    list({"Linear dimension=Dim", "Aligned dimension=DimAligned", "Rotated dimension=DimRotated", "Angle dimension=DimAngle",
          "Radial dimension=DimRadius", "Diameter dimension=DimDiameter", "Ordinate dimension=DimOrdinate", "Centre mark=Centermark",
          "Curve length=DimCurveLength", "Area=DimArea", "Volume=DimVolume", "Angle between faces=DimCreaseAngle", "-", "Leader",
          "Text block=Text", "Table", "Text dot=Dot", "Edit text=SetText", "Find text=FindText", "Letters as curves or solids=TextObject",
          "Text height by a factor=ScaleTextHeight", "-", "Hatch", "Edit hatch=HatchEdit", "Hatch base point=HatchBase",
          "Hatch boundary=HatchBoundary", "Import hatch patterns=ImportHatchPatterns", "Revision cloud=RevCloud", "Arrowheads on curves=Arrowhead", "-",
          "Move dimension text=DimMoveText", "Recentre dimension text=DimRecenterText", "Match annotation=MatchAnnotation",
          "Remove dimension overrides=DimRemoveOverrides", "Layer for dimensions=SetDimensionLayer", "Annotation styles=AnnotationStyles", "-",
          "Make 2-D drawing=Make2D", "Section", "Plan cut=SectionZ", "Flat profile=FlatProfile", "-", "New drawing sheet=Sheet",
          "Title block=TitleBlock"});
    ImGui::EndMenu();
  }
  layoutsUi_->menu();
  if (ImGui::BeginMenu("Tools")) {
    if (ImGui::BeginMenu("Object snap")) {
      if (ImGui::MenuItem("Object snaps on", nullptr, &snaps_.osnap)) savePrefs();
      ImGui::Separator();
      for (auto& n : snapNames())
        if (ImGui::MenuItem(n.label, nullptr, &(snaps_.*(n.flag)))) savePrefs();
      ImGui::Separator();
      if (ImGui::MenuItem("Project", nullptr, &snaps_.project)) savePrefs();
      if (ImGui::MenuItem("Osnap strip", nullptr, &snapBar_)) savePrefs();
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Record history", nullptr, history::recording()))
      runCommandLine(history::recording() ? "History No Yes" : "History Yes Yes");
    list({"Update history now=HistoryUpdate", "-", "Command history=CommandHistory", "Keyboard shortcuts=KeyboardShortcuts", "Macros", "Calculator=Calc",
          "Gumball alignment=GumballAlignment", "Grid snap spacing=SetSnap", "Ortho angle=OrthoAngle", "Nudge step=NudgeStep"});
    ImGui::Separator();
    menuCommand("Options", "Options");
    if (ImGui::BeginMenu("All commands")) {
      std::map<std::string, std::vector<const CommandDef*>> groups;
      for (auto* c : CommandRegistry::instance().all()) groups[c->group].push_back(c);
      for (auto& [g, cmds] : groups)
        if (ImGui::BeginMenu(g.c_str())) {
          for (auto* c : cmds)
            if (ImGui::MenuItem(c->name.c_str())) startCommand(c->name);
          ImGui::EndMenu();
        }
      ImGui::EndMenu();
    }
    menuCommand("Grasshopper", "Grasshopper");
    if (ImGui::MenuItem("Akriti nodes", nullptr, showNodes_)) showNodes_ = !showNodes_;
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Analyze")) {
    list({"Point=EvaluatePt", "Length", "Distance", "Angle", "Radius", "Diameter", "Bounding box=BoundingBox", "-", "Curve>",
          "Curvature graph on=CurvatureGraph", "Curvature graph off=CurvatureGraphOff", "Curvature circle=Curvature",
          "Deviation=CrvDeviation", "Continuity=GCon", "<", "Surface>", "Curvature colours=CurvatureAnalysis",
          "Curvature colours off=CurvatureAnalysisOff", "Draft angle=DraftAngleAnalysis", "Draft angle off=DraftAngleAnalysisOff",
          "Zebra", "Zebra off=ZebraOff", "Environment map=EMap", "Environment map off=EMapOff", "<", "Mass properties>", "Area",
          "Area centroid=AreaCentroid", "Area moments=AreaMoments", "Volume", "Volume centroid=VolumeCentroid",
          "Volume moments=VolumeMoments", "Hydrostatics", "Volume shared with a box=CutVolume", "<", "Thickness=ThicknessAnalysis", "Thickness off=ThicknessAnalysisOff", "Clash", "Edge tools>", "Show naked edges=ShowEdges", "Hide naked edges=ShowEdgesOff",
          "Zoom to naked edges=ZoomNaked", "Edge continuity=EdgeContinuity", "<", "Direction=Dir", "Diagnostics>", "Check every object=Audit", "Check",
          "Select bad objects=SelBadObjects", "Extract bad surface=ExtractBadSrf", "List", "What", "<"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Render")) {
    list({"Render", "Preview=RenderPreview", "Part of the view>", "In the Render window=RenderWindow", "In the view=RenderInWindow", "Enlarged=RenderBlowup", "<",
          "All white=RenderArctic", "Named views to files=BatchRenderNamedViews", "Last picture=RenderOpenLastRendering", "Open a picture=RenderOpenRenderImage", "-",
          "Make a light>", "Point light=PointLight", "Spotlight", "Line that shines=LinearLight", "Panel that shines=RectangularLight", "From one direction=DirectionalLight", "-",
          "Move by its highlight=EditLightByHighlight", "Aim by looking out of it=EditLightByLooking", "Spotlight to the view=SetSpotlightToView", "View to the spotlight=SetViewToSpotlight", "Select lights=SelLight", "<",
          "Lights", "Sun", "Surroundings=Environments", "Ground=GroundPlane", "Settings=RenderSettings", "Pick what is sharp=SetViewFocusDistance", "-",
          "Animation>", "Turn round the model=SetTurntableAnimation", "Along a path=SetPathAnimation", "Fly through=SetFlythroughAnimation", "Sun through a day=SetOneDaySunAnimation", "Sun through the year=SetSeasonalSunAnimation", "-",
          "Play=PlayAnimation", "Record=RecordAnimation", "First picture=ViewFirstFrame", "Previous picture=ViewPreviousFrame", "Next picture=ViewNextFrame", "Last picture=ViewLastFrame", "Go to picture=ViewFrameNumber", "<", "-",
          "Rendered view=SetDisplayMode Rendered", "Shaded view=SetDisplayMode Shaded", "-", "Materials panel=Materials", "Material library=Libraries",
          "Assign material>", "To objects=AssignMaterial", "To faces=AssignMaterialToFaces", "To a layer=AssignMaterialToLayer",
          "To the layers of objects=RenderAssignMaterialToLayersOfObjects", "-", "Objects go by layer=MaterialByLayer",
          "Faces go by object=RemoveFaceMaterials", "<", "Assign texture=AssignTexture", "Material tools>",
          "Merge identical=RenderMergeIdenticalMaterials", "Match display colour=SynchronizeRenderColors",
          "List pictures=RenderReportImageFiles", "List missing pictures=RenderReportMissingImageFiles",
          "Read pictures again=RefreshAllTextures", "-", "Save a material=ExportMaterial", "Open a material=ImportMaterial", "<", "-",
          "Texture mapping>", "Planar=ApplyPlanarMapping", "Box=ApplyBoxMapping", "Cylindrical=ApplyCylindricalMapping",
          "Spherical=ApplySphericalMapping", "Surface=ApplySurfaceMapping", "Custom=ApplyCustomMapping", "-", "Unwrap",
          "UV editor=UVEditor", "Pack faces=PackTextures", "Unpack faces=UnpackTextures", "-", "Show handles=MappingWidget",
          "Hide handles=MappingWidgetOff", "Edit by numbers=EditMapping", "Match=MatchMapping", "Remove=RemoveMappingChannel", "-",
          "Turn the grain=GrainDirection", "Set part axes=ApplyOcsMapping", "<", "-", "Capture to file=ViewCaptureToFile"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Panels")) {
    const char* names[] = {"Properties", "Layers", "Display", "Views", "Sheets", "Python", "AI"};
    for (int i = 0; i < 7; ++i)
      if (ImGui::MenuItem(names[i])) rightBar_ = true, showSideTab_ = i;
    menuCommand("Materials", "Materials");
    menuCommand("Material library", "Libraries");
    menuCommand("UV editor", "UVEditor");
    ImGui::Separator();
    if (ImGui::MenuItem("Tools on the left", nullptr, &leftBar_)) savePrefs();
    if (ImGui::MenuItem("Panels on the right", nullptr, &rightBar_)) savePrefs();
    if (ImGui::MenuItem("Osnap strip", nullptr, &snapBar_)) savePrefs();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    menuCommand("Command help", "Help");
    menuCommand("Keyboard shortcuts", "KeyboardShortcuts");
    ImGui::Separator();
    if (ImGui::MenuItem("Example nodes: drilled panel")) loadDemoGraph();
    if (ImGui::MenuItem("Example nodes: data trees")) loadTreeDemoGraph();
    ImGui::Separator();
    if (ImGui::MenuItem("About Akriti")) showAbout_ = true;
    ImGui::EndMenu();
  }
  // The three screens, at the right end as on the Draft screen.
  const char* labels[3] = {"Draft 2D", "Model 3D", "BIM"};
  const Persona who[3] = {Persona::Draft, Persona::Model, Persona::Bim};
  float w = 0;
  for (auto* l : labels) w += ImGui::CalcTextSize(l).x + 26 * uiPx();
  ImGui::SameLine(ImGui::GetWindowWidth() - w - 6 * uiPx());
  for (int i = 0; i < 3; ++i) {
    bool on = persona_ == who[i];
    if (on) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1));
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    if (ImGui::SmallButton(labels[i])) setPersona(who[i]);
    if (on) ImGui::PopStyleColor(2);
    ImGui::SameLine(0, 8 * uiPx());
  }
  ImGui::EndMainMenuBar();
}

// ---- toolbars -----------------------------------------------------------------------------------

// An icon button: left click runs one command, right click another, and the tooltip says both.
void App::toolButton(const char* left, const char* right, float size) {
  ImGui::PushID(left);
  ImVec2 p = ImGui::GetCursorScreenPos();
  const bool hit = ImGui::InvisibleButton("b", {size, size}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  std::string name = left;
  std::string head = name.substr(0, name.find(' '));
  auto& o = views_[activeView_].opt;
  bool on = session_.status() == CommandSession::Status::Collecting && session_.command() && session_.command()->name == name;
  on = on || (name == "Gumball" && gumballOn_) || (name == "Grid" && o.grid) || (name == "Crosshair" && crosshair_) ||
       (name == "Camera" && showCamera_) || (name == "SetDisplayMode Wireframe" && !o.shaded && !o.rendered) ||
       (name == "SetDisplayMode Shaded" && o.shaded && !o.rendered && !o.xray) ||
       (name == "SetDisplayMode Rendered" && o.rendered) || (name == "SetDisplayMode Ghosted" && o.shaded && !o.rendered && o.xray);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hot || on)
    dl->AddRectFilled(p, {p.x + size, p.y + size}, themed(held ? ImGuiCol_ButtonActive : on ? ImGuiCol_Header : ImGuiCol_ButtonHovered),
                      4 * uiPx());
  const float in = size * 0.12f;
  ImU32 ink = themed(ImGuiCol_Text), accent = lightTheme_ ? IM_COL32(214, 96, 10, 255) : IM_COL32(245, 150, 60, 255);
  drawIcon3d(dl, name, {p.x + in, p.y + in}, size - 2 * in, ink, accent);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_NoSharedDelay)) {
    auto about = [](const std::string& line) {
      std::string h = line.substr(0, line.find(' '));
      if (auto* c = CommandRegistry::instance().find(h)) return line + ": " + c->help;
      if (auto* c = findAppCommand(h)) return line + ": " + c->help;
      return line;
    };
    std::string tip = about(name);
    if (std::string k = shortcutFor(name); !k.empty()) tip += "  (" + k + ")";
    if (right) tip += "\nRight click, " + about(right);
    ImGui::SetTooltip("%s", tip.c_str());
  }
  const bool l = hit && ImGui::IsMouseReleased(ImGuiMouseButton_Left), r = hit && !l;
  ImGui::PopID();
  if (l && name == "Cancel") {
    if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
    else doc_.clearSelection(), subSel_.clear();
    asking_.reset();
    zoomWindow_ = false;
  } else if (l || (r && right)) {
    std::string cmd = l ? name : right;
    // Bare window commands ask for their options; view tools don't stop a running command.
    if (cmd.find(' ') == std::string::npos && findAppCommand(cmd) && !findAppCommand(cmd)->ask.empty()) startCommand(cmd);
    else runShortcut(cmd);
    focusInput_ = true;
  }
}

float App::toolbarHeight() const { return ImGui::GetFrameHeight() + 34 * uiPx() + 6 * uiPx(); }
float App::sideBarWidth() const { return 2 * 32 * uiPx() + 10 * uiPx(); }

std::vector<std::string> App::toolbarCommands(const std::string& name) const {
  auto low = [](std::string s) {
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
  };
  std::vector<std::string> out;
  for (auto& t : persona_ == Persona::Bim ? bimTabs() : modelTabs())
    if (low(t.name).rfind(low(name), 0) == 0) {
      for (auto& b : t.tools)
        for (const char* c : {b.left, b.right})
          if (c && *c != '|') out.push_back(c);
      break;
    }
  return out;
}

bool App::showToolbarTab(const std::string& name) {
  const auto& tabs = persona_ == Persona::Bim ? bimTabs() : modelTabs();
  auto low = [](std::string s) {
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
  };
  for (std::size_t i = 0; i < tabs.size(); ++i)
    if (low(tabs[i].name).rfind(low(name), 0) == 0) return toolTab_ = int(i), true;
  return false;
}

void App::toolbars(const ImVec2& pos, const ImVec2& size) {
  const auto& tabs = persona_ == Persona::Bim ? bimTabs() : modelTabs();
  toolTab_ = std::clamp(toolTab_, 0, int(tabs.size()) - 1);
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * uiPx(), 2 * uiPx()});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {2 * uiPx(), 2 * uiPx()});
  ImGui::Begin("##toolbars", nullptr, kPane | ImGuiWindowFlags_NoScrollWithMouse);
  const ImU32 line = themed(ImGuiCol_Border);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (int i = 0; i < int(tabs.size()); ++i) {
    bool on = i == toolTab_;
    ImVec2 ts = ImGui::CalcTextSize(tabs[i].name), p = ImGui::GetCursorScreenPos();
    ImVec2 box{ts.x + 14 * uiPx(), ImGui::GetFrameHeight() - 2 * uiPx()};
    // On a narrow window the last tabs go into a list; the open one always shows.
    if (p.x + box.x + (i + 1 < int(tabs.size()) ? 34 * uiPx() : 0) > pos.x + size.x - 8 * uiPx()) {
      if (ImGui::SmallButton(toolTab_ >= i ? (std::string(">> ") + tabs[toolTab_].name).c_str() : ">>")) ImGui::OpenPopup("more tabs");
      if (ImGui::BeginPopup("more tabs")) {
        for (int k = i; k < int(tabs.size()); ++k)
          if (ImGui::MenuItem(tabs[k].name, nullptr, k == toolTab_)) toolTab_ = k;
        ImGui::EndPopup();
      }
      ImGui::SameLine();
      break;
    }
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("tab", box)) toolTab_ = i;
    ImGui::PopID();
    if (on || ImGui::IsItemHovered())
      dl->AddRectFilled(p, {p.x + box.x, p.y + box.y}, themed(on ? ImGuiCol_TabSelected : ImGuiCol_TabHovered), 4 * uiPx(),
                        ImDrawFlags_RoundCornersTop);
    if (on) dl->AddLine({p.x, p.y + box.y - 1}, {p.x + box.x, p.y + box.y - 1}, IM_COL32(217, 115, 26, 255), 2 * uiPx());
    dl->AddText({p.x + 7 * uiPx(), p.y + (box.y - ts.y) / 2}, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled), tabs[i].name);
    ImGui::SameLine();
  }
  ImGui::NewLine();
  const float b = 32 * uiPx();
  const float right = pos.x + size.x - 8 * uiPx();
  std::vector<ToolButton> rest;
  for (auto& t : tabs[toolTab_].tools) {
    if (!rest.empty()) {
      rest.push_back(t);
      continue;
    }
    if (std::string(t.left) == "|") {
      ImVec2 p = ImGui::GetCursorScreenPos();
      dl->AddLine({p.x + 4 * uiPx(), p.y + 5 * uiPx()}, {p.x + 4 * uiPx(), p.y + b - 5 * uiPx()}, line, uiPx());
      ImGui::Dummy({9 * uiPx(), b});
    } else {
      // What doesn't fit goes under a button at the end.
      if (ImGui::GetCursorScreenPos().x + 2 * b > right) {
        rest.push_back(t);
        continue;
      }
      toolButton(t.left, t.right, b);
    }
    ImGui::SameLine();
  }
  if (!rest.empty()) {
    if (ImGui::Button(">>", {b * 0.8f, b})) ImGui::OpenPopup("more");
    if (ImGui::BeginPopup("more")) {
      int n = 0;
      for (auto& t : rest)
        if (std::string(t.left) != "|") {
          if (n++ % 6) ImGui::SameLine();
          toolButton(t.left, t.right, b);
        }
      ImGui::EndPopup();
    }
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

void App::sideBar(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * uiPx(), 4 * uiPx()});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  ImGui::Begin("##side tools", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
  // Rows shrink a little before the list has to scroll.
  const auto& tools = sideTools();
  const int rows = int(tools.size() + 1) / 2;
  const float b = std::clamp((size.y - 10 * uiPx()) / rows, 26 * uiPx(), 32 * uiPx());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (std::size_t i = 0; i < tools.size(); ++i) {
    auto& t = tools[i];
    if (i % 2) ImGui::SameLine();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 m = ImGui::GetIO().MousePos;
    const bool over = m.x >= p.x && m.x < p.x + b && m.y >= p.y && m.y < p.y + b && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const bool corner = !t.flyout.empty() && over && m.x > p.x + b * 0.66f && m.y > p.y + b * 0.66f;
    if (corner) {
      // The small triangle opens the relatives at once.
      ImGui::PushID(int(i));
      if (ImGui::InvisibleButton("c", {b, b})) ImGui::OpenPopup("fly");
      dl->AddRectFilled(p, {p.x + b, p.y + b}, themed(ImGuiCol_ButtonHovered), 4 * uiPx());
      drawIcon3d(dl, t.tool.left, {p.x + b * 0.12f, p.y + b * 0.12f}, b * 0.76f, themed(ImGuiCol_Text),
                 lightTheme_ ? IM_COL32(214, 96, 10, 255) : IM_COL32(245, 150, 60, 255));
      ImGui::PopID();
    } else {
      // Holding the button down opens them too.
      if (over && !t.flyout.empty() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
          ImGui::GetIO().MouseDownDuration[0] > 0.35f && ImGui::GetIO().MouseDownDuration[0] < 0.6f) {
        ImGui::PushID(int(i));
        if (!ImGui::IsPopupOpen("fly")) ImGui::OpenPopup("fly");
        ImGui::PopID();
      }
      toolButton(t.tool.left, t.tool.right, b);
    }
    if (!t.flyout.empty())
      dl->AddTriangleFilled({p.x + b - 2 * uiPx(), p.y + b - 7 * uiPx()}, {p.x + b - 2 * uiPx(), p.y + b - 2 * uiPx()},
                            {p.x + b - 7 * uiPx(), p.y + b - 2 * uiPx()}, themed(ImGuiCol_TextDisabled));
    ImGui::PushID(int(i));
    ImGui::SetNextWindowPos({p.x + b + 2 * uiPx(), p.y});
    if (ImGui::BeginPopup("fly", ImGuiWindowFlags_NoMove)) {
      for (std::size_t k = 0; k < t.flyout.size(); ++k) {
        if (k % 6) ImGui::SameLine();
        const bool down = ImGui::IsMouseReleased(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Right);
        toolButton(t.flyout[k].left, t.flyout[k].right, 32 * uiPx());
        if (down && ImGui::IsItemHovered()) ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

// ---- viewports: titles, tabs, axes ----------------------------------------------------------------

void App::drawAxisIcon(const ViewPanel& v, ImDrawList* dl, ImVec2 corner) const {
  const float u = uiPx(), len = 20 * u;
  ImVec2 o{corner.x + 30 * u, corner.y - 30 * u};
  const Vec3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const ImU32 col[3] = {IM_COL32(190, 40, 40, 255), IM_COL32(30, 140, 50, 255), IM_COL32(40, 70, 190, 255)};
  const char* name[3] = {"x", "y", "z"};
  for (int i = 0; i < 3; ++i) {
    float x = float(ax[i].dot(v.cam.right())), y = -float(ax[i].dot(v.cam.up()));
    if (std::hypot(x, y) < 0.05f) continue;
    ImVec2 e{o.x + x * len, o.y + y * len};
    dl->AddLine(o, e, col[i], 1.5f * u);
    ImVec2 ts = ImGui::CalcTextSize(name[i]);
    dl->AddText({o.x + x * len * 1.35f - ts.x / 2, o.y + y * len * 1.35f - ts.y / 2}, col[i], name[i]);
  }
}

// The title at a view's top left: click makes it active, double click maximises, the arrow or
// a right click opens the view's menu.
void App::viewportTitle(ViewPanel& v, int index, ImVec2 p0) {
  const float u = uiPx();
  std::string title = modelView(index) ? render::viewName(v.cam.kind) : layoutsUi_->title(index);
  v.titleSize = {0, 0};
  if (title.empty()) return;  // a layout page has its tab only
  if (modelView(index) && v.cam.kind == render::ViewKind::Perspective && v.cam.parallel) title = "Parallel";
  if (v.locked && modelView(index)) title += " (locked)";
  const bool dark = v.opt.background[0] < 0.5f, active = activeView_ == index;
  ImVec2 ts = ImGui::CalcTextSize(title.c_str());
  ImVec2 box{ts.x + 26 * u, ts.y + 6 * u};
  ImVec2 p{p0.x + 4 * u, p0.y + 4 * u};
  v.titleSize = {box.x + 4 * u, box.y + 4 * u};
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##title", box, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hot = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (active || hot)
    dl->AddRectFilled(p, {p.x + box.x, p.y + box.y}, active ? IM_COL32(217, 115, 26, 230) : IM_COL32(255, 255, 255, 150), 3 * u);
  ImU32 tc = active ? IM_COL32(255, 255, 255, 255) : dark ? IM_COL32(225, 225, 225, 255) : IM_COL32(50, 50, 50, 255);
  dl->AddText({p.x + 6 * u, p.y + 3 * u}, tc, title.c_str());
  ImVec2 a{p.x + ts.x + 12 * u, p.y + box.y / 2 - 2 * u};
  dl->AddTriangleFilled(a, {a.x + 8 * u, a.y}, {a.x + 4 * u, a.y + 5 * u}, tc);
  if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) activeView_ = index;
  const bool arrow = ImGui::GetIO().MousePos.x > a.x - 3 * u;
  if (modelView(index) && hot && !arrow && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) maximized_ = maximized_ < 0 ? index : -1;
  if (hot && (ImGui::IsMouseReleased(ImGuiMouseButton_Right) || (arrow && ImGui::IsMouseReleased(ImGuiMouseButton_Left)))) {
    activeView_ = index;
    ImGui::OpenPopup("viewmenu");
  }
  ImGui::SetNextWindowPos({p.x, p.y + box.y + 2 * u}, ImGuiCond_Appearing);
  if (!ImGui::BeginPopup("viewmenu")) return;
  auto& o = v.opt;
  if (modelView(index)) {
    menuCommand(maximized_ < 0 ? "Maximize" : "Restore", "MaxViewport");
    ImGui::Separator();
  }
  if (ImGui::BeginMenu("Zoom")) {
    for (auto* z : {"Window", "Extents", "Selected", "Target", "All"})
      menuCommand(z, (std::string("Zoom ") + z).c_str());
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Set view")) {
    for (auto* n : {"Top", "Bottom", "Left", "Right", "Front", "Back", "Perspective"})
      menuCommand(n, (std::string("SetView ") + n).c_str(), title == n);
    ImGui::Separator();
    menuCommand("Isometric", "Isometric");
    menuCommand("Plan", "Plan");
    menuCommand("Undo view change", "UndoView");
    menuCommand("Redo view change", "RedoView");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Set CPlane")) {
    menuCommand("Origin", "CPlaneOrigin");
    menuCommand("Elevation", "CPlaneElevation");
    menuCommand("To object", "CPlaneObject");
    menuCommand("3 points", "CPlane3Pt");
    if (ImGui::MenuItem("Back to the view's own")) v.cam.customCPlane.reset();
    ImGui::EndMenu();
  }
  if (v.cam.kind == render::ViewKind::Perspective) {
    if (ImGui::MenuItem("Parallel projection", nullptr, v.cam.parallel)) runShortcut(v.cam.parallel ? "Perspective" : "Parallel");
    menuCommand("Lens length", "ZoomLens");
  }
  if (ImGui::BeginMenu("Named views")) {
    viewsPanel();
    ImGui::EndMenu();
  }
  ImGui::Separator();
  menuCommand("Wireframe", "SetDisplayMode Wireframe", !o.shaded && !o.rendered);
  menuCommand("Shaded", "SetDisplayMode Shaded", o.shaded && !o.rendered && !o.xray);
  menuCommand("Rendered", "SetDisplayMode Rendered", o.rendered);
  menuCommand("Ghosted", "SetDisplayMode Ghosted", o.shaded && !o.rendered && o.xray);
  ImGui::Separator();
  menuCommand("Show grid", "Grid", o.grid);
  menuCommand("Lock view", "LockViewport", v.locked);
  menuCommand("Capture to file", "ViewCaptureToFile");
  ImGui::Separator();
  if (modelView(index)) {
    if (ImGui::BeginMenu("Viewport layout")) {
      menuCommand("4 viewports", "4View");
      menuCommand("3 viewports", "3View");
      ImGui::Separator();
      menuCommand("Split top and bottom", "SplitViewportHorizontal");
      menuCommand("Split side by side", "SplitViewportVertical");
      menuCommand("New viewport", "NewViewport");
      menuCommand("New viewport window", "NewFloatingViewport");
      menuCommand(paneOf(index) && paneOf(index)->floating ? "Back among the others" : "Into its own window", "ToggleFloatingViewport");
      menuCommand("Close viewport", "CloseViewport");
      ImGui::EndMenu();
    }
    menuCommand("Viewport properties", "ViewportProperties");
  }
  ImGui::EndPopup();
}

// The four views, then the layout pages, then the drawing sheets.
void App::viewportTabs(const ImVec2& pos, const ImVec2& size) { layoutsUi_->tabs(pos, size); }

// ---- panels on the right ----------------------------------------------------------------------------

void App::sidePanel(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##side", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse);
  // Drag the left border to change the width.
  const float pad = ImGui::GetStyle().WindowPadding.y;
  ImGui::SetCursorScreenPos({pos.x, pos.y + pad});
  ImGui::InvisibleButton("##width", {5 * uiPx(), size.y - 2 * pad - 1});
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (ImGui::IsItemActive()) rightWidth_ = std::clamp(rightWidth_ - double(ImGui::GetIO().MouseDelta.x / uiPx()), 180.0, 900.0);
  if (ImGui::IsItemDeactivated()) savePrefs();
  ImGui::SetCursorScreenPos({pos.x + ImGui::GetStyle().WindowPadding.x, pos.y + ImGui::GetStyle().WindowPadding.y});
  int at = 0;
  auto tab = [&](const char* name) {
    int me = at++;
    return ImGui::BeginTabItem(name, nullptr, showSideTab_ == me ? ImGuiTabItemFlags_SetSelected : 0);
  };
  // The tabs stay; what is under them scrolls.
  auto body = [](auto&& panel) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::BeginChild("body");
    ImGui::PopStyleColor();
    panel();
    ImGui::EndChild();
    ImGui::EndTabItem();
  };
  if (ImGui::BeginTabBar("side", ImGuiTabBarFlags_FittingPolicyScroll)) {
    if (tab("Properties")) body([&] { propertiesPanel(); });
    if (tab("Layers")) body([&] { layersPanel(); });
    if (ImGui::BeginTabItem("Materials", nullptr, showSideTab_ == kMaterialsTab ? ImGuiTabItemFlags_SetSelected : 0))
      body([&] { materialsUi_->draw(); });
    if (tab("Display")) body([&] { displayPanel(); });
    if (tab("Views")) body([&] { viewsPanel(); });
    if (tab("Sheets")) body([&] { sheetsPanel(); });
    if (tab("Python")) body([&] { pythonPanel(); });
    if (tab("AI")) body([&] { ai_->tab(); });
    if (persona_ == Persona::Bim && tab("Schedule")) body([&] { schedulePanel(); });
    showSideTab_ = -1;
    ImGui::EndTabBar();
  }
  ImGui::End();
}

// How the active view is drawn, and its camera.
void App::displayPanel() {
  auto& v = views_[activeView_];
  auto& o = v.opt;
  ImGui::Text("View: %s", render::viewName(v.cam.kind));
  const char* modes[] = {"Wireframe", "Shaded", "Rendered", "Ghosted"};
  int m = o.rendered ? 2 : !o.shaded ? 0 : o.xray ? 3 : 1;
  if (ImGui::Combo("Mode", &m, modes, 4)) displayModeCommand(std::string("SetDisplayMode ") + modes[m]);
  ImGui::SeparatorText("Show");
  ImGui::Checkbox("Grid", &o.grid);
  ImGui::Checkbox("Grid axes", &o.axes);
  ImGui::Checkbox("Edges", &o.edges);
  if (o.rendered) {
    ImGui::Checkbox("Shadows", &o.shadows);
    ImGui::Checkbox("Ground plane", &o.groundPlane);
  }
  if (ImGui::Checkbox("Crosshair", &crosshair_)) savePrefs();
  ImGui::ColorEdit3("Background", o.background.data(), ImGuiColorEditFlags_NoInputs);
  ImGui::SeparatorText("Camera");
  if (v.cam.perspective()) {
    float lens = float(12.0 / std::tan(v.cam.fovYDeg * 3.14159265358979 / 360));
    if (ImGui::InputFloat("Lens (mm)", &lens, 0, 0, "%.0f", ImGuiInputTextFlags_EnterReturnsTrue) && lens > 1)
      viewCommand("ZoomLens " + std::to_string(lens));
  }
  double t[3] = {v.cam.target.x, v.cam.target.y, v.cam.target.z};
  if (ImGui::InputScalarN("Target", ImGuiDataType_Double, t, 3, nullptr, nullptr, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue)) {
    saveView(v);
    v.cam.target = {t[0], t[1], t[2]};
  }
  Vec3 e = v.cam.eye();
  if (v.cam.perspective()) ImGui::Text("Camera: %.1f, %.1f, %.1f", e.x, e.y, e.z);
  ImGui::Checkbox("Lock this view", &v.locked);
}

void App::viewsPanel() {
  static std::string name;
  ImGui::SetNextItemWidth(-70 * uiPx() > -200 ? 150 * uiPx() : 150 * uiPx());
  bool go = ImGui::InputTextWithHint("##viewname", "Name for this view", &name, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if ((ImGui::Button("Save") || go) && !name.empty()) viewCommand("NamedView Save " + name), name.clear();
  std::string restore, remove;
  bool any = false;
  for (auto& [k, val] : doc_.state().notes) {
    if (k.rfind("view:", 0) != 0) continue;
    any = true;
    ImGui::PushID(k.c_str());
    if (ImGui::SmallButton("x")) remove = k.substr(5);
    ImGui::SameLine();
    if (ImGui::Selectable(k.substr(5).c_str())) restore = k.substr(5);
    ImGui::PopID();
  }
  if (!any) ImGui::TextDisabled("Saved views are listed here.");
  if (!restore.empty()) viewCommand("NamedView Restore " + restore);
  if (!remove.empty()) viewCommand("NamedView Delete " + remove);
}

// ---- object snaps and selection filter ---------------------------------------------------------------

void App::snapBar(const ImVec2& pos, const ImVec2& size) {
  const float u = uiPx();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 3 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {3 * u, 2 * u});
  anyMesh_ = std::any_of(cache_.entries().begin(), cache_.entries().end(), [](auto& e) { return e.second.mesh && !e.second.mesh->meshVertices.empty(); });
  ImGui::Begin("##osnaps", nullptr, kPane | ImGuiWindowFlags_NoScrollWithMouse);
  auto head = [&](const char* name, bool on) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? themed(ImGuiCol_TabSelected) : 0);
    ImGui::PushStyleColor(ImGuiCol_Text, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    bool hit = ImGui::Button(name);
    ImGui::PopStyleColor(2);
    ImGui::SameLine();
    return hit;
  };
  if (head("Osnap", !snapBarFilter_)) snapBarFilter_ = false;
  if (head("Filter", snapBarFilter_)) snapBarFilter_ = true;
  ImGui::Dummy({4 * u, 1});
  ImGui::SameLine();
  bool changed = false;
  if (snapBarFilter_) {
    struct F {
      const char* name;
      bool SelectionFilter::*flag;
    };
    using S = SelectionFilter;
    static const F fs[] = {{"Points", &S::points}, {"Curves", &S::curves}, {"Surfaces", &S::surfaces},
                           {"Polysurfaces", &S::polysurfaces}, {"Meshes", &S::meshes}, {"Annotations", &S::annotations},
                           {"Edges", &S::edges}, {"Faces", &S::faces}};
    ImGui::BeginDisabled(!selFilter_.on);
    for (auto& f : fs) {
      changed |= ImGui::Checkbox(f.name, &(selFilter_.*(f.flag)));
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        // Right click: only this kind; again: everything.
        bool alone = selFilter_.*(f.flag);
        for (auto& g : fs)
          if (g.flag != f.flag) alone = alone && !(selFilter_.*(g.flag));
        for (auto& g : fs) selFilter_.*(g.flag) = alone || g.flag == f.flag;
        changed = true;
      }
      ImGui::SameLine(0, 10 * u);
    }
    ImGui::EndDisabled();
    bool off = !selFilter_.on;
    if (ImGui::Checkbox("Disable", &off)) selFilter_.on = !off, changed = true;
    if (changed) applyFilterChange();
  } else {
    ImGui::BeginDisabled(!snaps_.osnap);
    for (auto& n : snapNames()) {
      if (n.flag == &SnapSettings::vertex && !snaps_.vertex && !anyMesh_) continue;  // only with meshes to snap to
      bool on = snaps_.*(n.flag), once = oneShot_ == n.flag;
      if (once) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(214, 96, 10, 255));
      if (ImGui::Checkbox(n.label, &on)) {
        // Shift: this snap for one point only.
        if (ImGui::GetIO().KeyShift) oneShot_ = pointWanted() ? n.flag : nullptr;
        else snaps_.*(n.flag) = on, solo_ = nullptr, changed = true;
      }
      if (once) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s\nRight click: only this one, and again to bring the others back.\nShift+click: for the next point only.", n.tip);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        if (solo_ == n.flag) {
          for (auto& k : snapNames()) snaps_.*(k.flag) = soloKeep_.*(k.flag);
          snaps_.*(n.flag) = false;
          solo_ = nullptr;
        } else {
          if (!solo_) soloKeep_ = snaps_;
          for (auto& k : snapNames()) snaps_.*(k.flag) = k.flag == n.flag;
          solo_ = n.flag;
        }
        changed = true;
      }
      ImGui::SameLine(0, 10 * u);
    }
    ImGui::TextDisabled("|");
    ImGui::SameLine(0, 10 * u);
    changed |= ImGui::Checkbox("Project", &snaps_.project);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Snapped points go down onto the construction plane");
    ImGui::SameLine(0, 10 * u);
    ImGui::EndDisabled();
    bool off = !snaps_.osnap;
    if (ImGui::Checkbox("Disable", &off)) snaps_.osnap = !off, changed = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Hold Alt to turn snaps the other way for a moment");
  }
  if (changed) savePrefs();
  ImGui::End();
  ImGui::PopStyleVar(2);
}

// ---- status bar -----------------------------------------------------------------------------------------

void App::statusBar(const ImVec2& pos, const ImVec2& size) {
  const float u = uiPx();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * u, 3 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6 * u, 2 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {3 * u, 0});
  ImGui::Begin("##status", nullptr, kPane | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool changed = false;
  auto flat = [&](const char* id, const std::string& text, float w) {
    ImGui::PushStyleColor(ImGuiCol_Button, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
    bool hit = ImGui::Button((text + "##" + id).c_str(), {w, 0});
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return hit;
  };
  auto pane = [&](const char* label, bool on, const char* tip) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(0.85f, 0.45f, 0.10f, 0.30f) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    bool hit = ImGui::Button(label);
    ImGui::PopStyleColor(2);
    if (on) {
      ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      dl->AddLine({a.x, b.y - 1}, {b.x, b.y - 1}, IM_COL32(217, 115, 26, 255), 2 * u);
    }
    if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip);
    if (hit) changed = true;
    return hit;
  };
  if (flat("bar", leftBar_ ? "<" : ">", 0)) leftBar_ = !leftBar_, changed = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tools on the left");
  ImGui::SameLine();
  if (flat("cp", worldCoords_ ? "World" : "CPlane", 56 * u)) worldCoords_ = !worldCoords_, changed = true;
  ImGui::SameLine();
  // Cursor position in the chosen axes, then the distance from the last point.
  char b[128] = "x            y            z";
  if (hoverValid_) {
    Vec3 p = hoverSnap_.point;
    if (!worldCoords_) {
      Plane cp = views_[hoverView_ >= 0 ? hoverView_ : activeView_].cam.cplane();
      Vec3 d = p - cp.origin;
      p = {d.dot(cp.xAxis), d.dot(cp.yAxis), d.dot(cp.normal())};
    }
    for (double* q : {&p.x, &p.y, &p.z})
      if (std::abs(*q) < 5e-4) *q = 0;
    std::snprintf(b, sizeof b, "x %.3f  y %.3f  z %.3f", p.x, p.y, p.z);
  }
  flat("xyz", b, 250 * u);
  ImGui::SameLine();
  auto base = trackBase();
  if (hoverValid_ && base && pointWanted()) std::snprintf(b, sizeof b, "%.3f mm", (hoverSnap_.point - *base).length());
  else std::snprintf(b, sizeof b, "%s", unitName(doc_.state().units));
  flat("delta", b, 90 * u);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Units, or the distance from the last point while drawing");
  ImGui::SameLine();
  layersUi_->statusPane();
  ImGui::SameLine(0, 10 * u);
  if (pane("Grid Snap", snaps_.grid, "Points land on the grid (F9). Right click: spacing")) snaps_.grid = !snaps_.grid;
  if (ImGui::BeginPopupContextItem("gs")) {
    double st = snaps_.gridStep;
    ImGui::SetNextItemWidth(90 * u);
    if (ImGui::InputDouble("Spacing (mm)", &st, 0, 0, "%g") && st > 0) snaps_.gridStep = st, savePrefs();
    for (double q : {1.0, 5.0, 10.0, 50.0, 100.0, 304.8})
      if (ImGui::MenuItem((q == 304.8 ? std::string("1 foot") : std::to_string(int(q)) + " mm").c_str(), nullptr, snaps_.gridStep == q))
        snaps_.gridStep = q, savePrefs();
    ImGui::Separator();
    menuCommand("Grid lines", "Grid", views_[activeView_].opt.grid);
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (pane("Ortho", snaps_.ortho, "Hold points to steps of the ortho angle (F8, or Shift for a moment). Right click: angle"))
    snaps_.ortho = !snaps_.ortho;
  if (ImGui::BeginPopupContextItem("or")) {
    for (double q : {90.0, 60.0, 45.0, 30.0, 15.0})
      if (ImGui::MenuItem((std::to_string(int(q)) + " degrees").c_str(), nullptr, snaps_.orthoAngle == q)) snaps_.orthoAngle = q, savePrefs();
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (pane("Planar", snaps_.planar, "Keep points level with the last one")) snaps_.planar = !snaps_.planar;
  ImGui::SameLine();
  if (pane("SmartTrack", smartTrack_, "Rest on a snap for a moment: lines through that point then hold the cursor")) runShortcut("SmartTrack");
  ImGui::SameLine();
  if (pane("Osnap", snaps_.osnap && snapBar_, "Object snaps. Right click: which ones")) {
    if (!snapBar_) snapBar_ = snaps_.osnap = true;
    else snaps_.osnap = !snaps_.osnap;
  }
  if (ImGui::BeginPopupContextItem("os")) {
    for (auto& n : snapNames())
      if (ImGui::MenuItem(n.label, nullptr, &(snaps_.*(n.flag)))) savePrefs();
    ImGui::Separator();
    if (ImGui::MenuItem("Snap to points behind surfaces", nullptr, &snapOccluded_)) savePrefs();
    if (ImGui::MenuItem("Osnap strip", nullptr, &snapBar_)) savePrefs();
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (pane("Gumball", gumballOn_, "Handles for moving, turning and scaling the selection. Right click: alignment")) gumballOn_ = !gumballOn_;
  if (ImGui::BeginPopupContextItem("gb")) {
    if (ImGui::MenuItem("Align to CPlane", nullptr, gumballAlign_ == GumballAlign::CPlane)) gumballAlign_ = GumballAlign::CPlane, savePrefs();
    if (ImGui::MenuItem("Align to World", nullptr, gumballAlign_ == GumballAlign::World)) gumballAlign_ = GumballAlign::World, savePrefs();
    ImGui::Separator();
    if (ImGui::MenuItem("Reset gumball", nullptr, false, !gumball_.placedFor.empty())) gumball_.placedFor.clear();
    ImGui::TextDisabled("Ctrl-drag the centre square to move the gumball itself.");
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (pane("Record History", history::recording(), "Lofts and other results follow their curves when they change"))
    runCommandLine(history::recording() ? "History No Yes" : "History Yes Yes");
  ImGui::SameLine();
  if (pane("Filter", selFilter_.on, "Selection filter. Right click: which kinds can be picked")) {
    if (snapBar_ && snapBarFilter_) selFilter_.on = !selFilter_.on, applyFilterChange();
    else snapBar_ = snapBarFilter_ = true;
  }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("selfilter");
  selectionFilterPopup();
  ImGui::SameLine(0, 10 * u);
  // Information, one piece at a time.
  std::string info;
  switch (infoPane_ % 4) {
    case 0:
      info = doc_.selection().empty() ? doc_.summary()
                                      : std::to_string(doc_.selection().size()) + " object" + (doc_.selection().size() == 1 ? "" : "s") + " selected";
      break;
    case 1: {
      char t[64];
      std::snprintf(t, sizeof t, "Tolerance %g mm", doc_.state().absoluteTolerance);
      info = t;
      break;
    }
    case 2: info = gpu_.info().adapter + " (" + gpu_.info().backend + ")"; break;
    default: {
      char t[96];
      std::snprintf(t, sizeof t, "%llu triangles, %.0f frames a second", (unsigned long long)cache_.triangleCount(), fps_);
      info = t;
    }
  }
  float end = pos.x + size.x - 30 * u;
  float w = std::max(40 * u, end - ImGui::GetCursorScreenPos().x);
  if (flat("info", info, w)) ++infoPane_;
  ImGui::SameLine();
  if (flat("rbar", rightBar_ ? ">" : "<", 0)) rightBar_ = !rightBar_, changed = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Panels on the right");
  if (changed) savePrefs();
  ImGui::End();
  ImGui::PopStyleVar(3);
}

// ---- command area ----------------------------------------------------------------------------

void App::commandArea(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##command", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  float inputH = ImGui::GetFrameHeightWithSpacing();
  // Drag the lower border for more or fewer lines of history.
  {
    ImVec2 keep = ImGui::GetCursorPos();
    ImGui::SetCursorScreenPos({pos.x, pos.y + size.y - 5 * uiPx()});
    ImGui::InvisibleButton("##rows", {size.x, 5 * uiPx()});
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive()) {
      float rows = (ImGui::GetIO().MousePos.y - pos.y - ImGui::GetFrameHeight() - 14 * uiPx()) / ImGui::GetTextLineHeightWithSpacing();
      cmdRows_ = std::clamp(int(std::lround(rows)), 1, 20);
      scrollLog_ = true;
    }
    if (ImGui::IsItemDeactivated()) savePrefs();
    ImGui::SetCursorPos(keep);
  }
  ImGui::BeginChild("log", {0, -inputH}, ImGuiChildFlags_None);
  for (auto& l : log_) {
    bool err = l.find("failed") != std::string::npos || l.find("Unknown") != std::string::npos ||
               l.find(": the ") != std::string::npos || l.find("error") != std::string::npos;
    if (err) ImGui::PushStyleColor(ImGuiCol_Text, lightTheme_ ? ImVec4(0.75f, 0.15f, 0.10f, 1) : ImVec4(0.95f, 0.55f, 0.45f, 1));
    ImGui::TextUnformatted(l.c_str());
    if (err) ImGui::PopStyleColor();
  }
  if (scrollLog_) {
    ImGui::SetScrollHereY(1.0f);
    scrollLog_ = false;
  }
  ImGui::EndChild();

  std::string prompt = asking_ ? asking_->ask + (asking_->def.empty() ? "" : " <" + asking_->def + ">")
                       : session_.status() == CommandSession::Status::Collecting ? promptText()
                                                                                 : "Command";
  if (std::string held = aidsText(); !held.empty() && !asking_) prompt += " [" + held + "]";
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(lightTheme_ ? ImVec4(0.72f, 0.33f, 0.02f, 1) : ImVec4(0.95f, 0.75f, 0.35f, 1), "%s:", prompt.c_str());
  ImGui::SameLine();
  // Choices can be clicked, as Rhino's command-line options can.
  if (asking_ && !asking_->options.empty()) {
    std::string pick;
    for (auto& o : asking_->options) {
      if (ImGui::SmallButton(o.c_str())) pick = o;
      ImGui::SameLine();
    }
    if (!pick.empty()) {
      answerAsking(pick);
      focusInput_ = true;
    }
  } else if (optionRow()) {
    focusInput_ = true;
  }
  ImGui::SetNextItemWidth(-1);
  const ImGuiID boxId = ImGui::GetID("##cmd");
  if (focusInput_) {
    // Asking again while the box has the keys would drop what is typed in this frame.
    if (ImGui::GetActiveID() != boxId) ImGui::SetKeyboardFocusHere();
    focusInput_ = false;
  }
  auto cb = [](ImGuiInputTextCallbackData* d) -> int {
    auto* self = static_cast<App*>(d->UserData);
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
      if (self->spaceEnter_) {  // typed after that Space, before the line was taken
        appendUtf8(self->typedAhead_, d->EventChar);
        return 1;
      }
      // Only at the end of the line: the text so far is what counts.
      if (d->EventChar != ' ') return 0;
      auto* state = ImGui::GetInputTextState(ImGui::GetActiveID());
      const std::string was = std::exchange(self->input_, state ? std::string(state->TextA.Data ? state->TextA.Data : "", std::size_t(state->TextLen)) : self->input_);
      if (!self->spaceSubmits()) {
        self->input_ = was;
        return 0;
      }
      self->spaceEnter_ = true;
      return 1;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
      if (self->cursorToEnd_) {
        d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen;
        self->cursorToEnd_ = false;
      }
      return 0;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
      // With nothing typed the arrow keys belong to the view; Ctrl+Up and Ctrl+Down recall lines.
      if (!self->suggestions_.empty() && self->historyPos_ < 0 && !ImGui::GetIO().KeyCtrl) {
        self->suggestAt_ = std::clamp(self->suggestAt_ + (d->EventKey == ImGuiKey_DownArrow ? 1 : -1), 0, int(self->suggestions_.size()) - 1);
        return 0;
      }
      if (self->history_.empty() || ImGui::GetIO().KeyAlt || (d->BufTextLen == 0 && !ImGui::GetIO().KeyCtrl)) return 0;
      int n = int(self->history_.size());
      if (d->EventKey == ImGuiKey_UpArrow) self->historyPos_ = self->historyPos_ < 0 ? n - 1 : std::max(0, self->historyPos_ - 1);
      else if (self->historyPos_ >= 0) self->historyPos_ = self->historyPos_ + 1 >= n ? -1 : self->historyPos_ + 1;
      d->DeleteChars(0, d->BufTextLen);
      if (self->historyPos_ >= 0) d->InsertChars(0, self->history_[self->historyPos_].c_str());
    } else if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion && d->BufTextLen > 0 && !self->suggestions_.empty()) {
      d->DeleteChars(0, d->BufTextLen);
      d->InsertChars(0, self->suggestions_[std::size_t(std::clamp(self->suggestAt_, 0, int(self->suggestions_.size()) - 1))].c_str());
    }
    return 0;
  };
  spaceEnter_ = false;
  typedAhead_.clear();
  ImGuiIO& io = ImGui::GetIO();
  const bool keep = std::exchange(io.ConfigInputTextEnterKeepActive, true);
  bool enter = ImGui::InputText("##cmd", &input_,
                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                                    ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackCharFilter |
                                    ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_EscapeClearsAll,  // not back to what it held first
                                cb, this);
  io.ConfigInputTextEnterKeepActive = keep;
  bool inputActive = ImGui::IsItemActive();
  cmdActive_ = inputActive;
  enter = enter || spaceEnter_;
  ImVec2 inputPos = ImGui::GetItemRectMin();
  const float under = ImGui::GetItemRectMax().y;
  if (ImGui::BeginPopupContextItem("recent")) {
    // Right-click: the last commands, newest first.
    std::set<std::string> seen;
    std::string pick;
    for (std::size_t i = history_.size(); i-- > 0 && seen.size() < 20;)
      if (seen.insert(history_[i]).second && ImGui::MenuItem(history_[i].c_str())) pick = history_[i];
    if (!pick.empty()) runCommandLine(pick);
    ImGui::EndPopup();
  }
  if (enter) {
    submitInput();
    feedTyped(typedAhead_);
    // The box keeps the keys and shows what is left.
    if (auto* state = ImGui::GetInputTextState(boxId)) state->ReloadUserBufAndMoveToEnd();
    focusInput_ = true;
  }
  // The commands that match, in a list under the line. Arrows choose, Enter or a click runs. The press of
  // that click takes the keys from the box, so the list stays while the mouse is on it.
  const ImVec2 mouse = io.MousePos;
  const bool onList = !suggestions_.empty() && mouse.x >= suggestBox_.x && mouse.x < suggestBox_.z && mouse.y >= suggestBox_.y && mouse.y < suggestBox_.w;
  suggestions_.clear();
  if (historyPos_ >= 0 && (historyPos_ >= int(history_.size()) || history_[std::size_t(historyPos_)] != input_)) historyPos_ = -1;
  if ((inputActive || onList) && !input_.empty() && session_.status() != CommandSession::Status::Collecting &&
      input_.find(' ') == std::string::npos && !asking_ && historyPos_ < 0)
    suggestions_ = completeCommand(input_);
  if (suggestions_.size() > 100) suggestions_.resize(100);
  if (input_ != suggestFor_) suggestFor_ = input_, suggestAt_ = -1;
  if (!suggestions_.empty()) suggestList(inputPos, under);
  ImGui::End();
}

void App::suggestList(ImVec2 box, float under) {
  const float u = uiPx(), lh = ImGui::GetTextLineHeight() + 4 * u;
  // The rest of the first name, dim, after what is typed.
  const std::string& first = suggestions_[std::size_t(std::max(0, suggestAt_))];
  if (first.size() > input_.size() && ImGui::GetInputTextState(ImGui::GetActiveID())) {
    std::string a = first.substr(0, input_.size()), b = input_;
    for (auto& c : a) c = char(std::tolower((unsigned char)c));
    for (auto& c : b) c = char(std::tolower((unsigned char)c));
    if (a == b) ImGui::GetWindowDrawList()->AddText({box.x + ImGui::GetStyle().FramePadding.x + ImGui::CalcTextSize(input_.c_str()).x + u, box.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), first.c_str() + input_.size());
  }
  const int shown = std::min(int(suggestions_.size()), 12);
  const ImVec2 size{620 * u, float(shown) * lh + 8 * u}, at{box.x, under + 2 * u};
  suggestBox_ = {at.x, at.y - 3 * u, at.x + size.x, at.y + size.y};
  ImGui::SetNextWindowPos(at);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * u, 4 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  std::string pick;
  if (ImGui::Begin("##suggest", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    auto* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < int(suggestions_.size()); ++i) {
      const std::string& name = suggestions_[std::size_t(i)];
      const ImVec2 o = ImGui::GetCursorScreenPos();
      ImGui::PushID(i);
      if (ImGui::Selectable("##c", i == std::max(0, suggestAt_), ImGuiSelectableFlags(ImGuiSelectableFlags_SelectOnClick), {0, lh})) pick = name;
      ImGui::PopID();
      if (i == suggestAt_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY();
      if (!ImGui::IsItemVisible()) continue;
      dl->AddText({o.x + 4 * u, o.y + 2 * u}, ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
      auto* c = CommandRegistry::instance().find(name);
      auto* w = c ? nullptr : findAppCommand(name);
      if (c || w) dl->AddText({o.x + 230 * u, o.y + 2 * u}, ImGui::GetColorU32(ImGuiCol_TextDisabled), (c ? c->help : w->help).c_str());
    }
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  if (pick.empty()) return;
  input_.clear();
  suggestions_.clear();
  suggestAt_ = -1;
  focusInput_ = true;
  startCommand(pick);
}

}  // namespace ak::app
