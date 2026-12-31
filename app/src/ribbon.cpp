// The named layout of the 3D and BIM screens: a ribbon whose groups have titles, the tools used most as large
// buttons with their name below and the others small with their name beside; and the names themselves.
// The classic toolbars (toolbars.cpp) hold the same commands; a test compares the two.
//
// A group is written as "Title: *big, small, small". A command may be followed by ~its right click, by =another
// name than the usual one, and by + for the relatives it has on the left side of the classic layout.
#include "ribbon.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace ak::app {

namespace {

struct Tab {
  const char* name;
  const char* classic;                       // the classic toolbar that has most of it
  std::vector<const char*> groups;
};

const std::vector<Tab>& tabs(bool bim) {
  static const std::vector<Tab> model = {
      {"Home", "Standard",
       {"File: *New, *Open~Import, *Save~SaveAs, Print, Export, Help",
        "Clipboard: *Paste, Cut, CopyToClipboard, Undo~Redo",
        "Change: *Move, *Copy, *Rotate~Rotate3D, *Scale~Scale1D+, Mirror, Array~ArrayPolar+, Join, Explode~ExtractSrf, Trim~Untrim, Split~SplitByPlane, "
        "Fillet+, FilletSrf+, BooleanUnion+, PointsOn~PointsOff+",
        "Select: *SelAll~SelNone, Invert, SelLast, SelPrev, SelLayer, SelColor, SelName, SelPt, SelCrv, SelOpenCrv, SelClosedCrv, SelSrf, SelPolysrf, SelText, SelDim, "
        "SelGroup, SelDup, SelBoundary, SelChain, Lasso, SelCircular, SelFence, SelBrush~SelBrushPoints, NamedSelections, SelectionFilterToggle",
        "Show and hide: *Hide~Show, *Isolate~Unisolate, Show, ShowSelected, HideSwap, Lock~Unlock, Unlock, UnlockSelected, LockSwap, IsolateLock~UnisolateLock",
        "Layers: *Layer~LayerStateManager, Properties, OneLayerOn~OneLayerOff",
        "BIM: *MakeBimElement, SendToLapin, BimUpdate, BimBackground, MakeFamily~EditFamily, PlaceFamily",
        "Tools: Gumball, Distance, Grasshopper"}},
      {"Curve", "Curve Tools",
       {"Change a curve: *Fillet~FilletCorners, *Offset, *Extend, *BlendCrv, Chamfer, Connect, ArcBlend, OffsetMultiple, TweenCurves, CloseCrv, Match, Divide, SubCrv, ExtractSubCrv, CrvSeam",
        "Rebuild: *Rebuild, *FitCrv, Fair, SimplifyCrv, RebuildCrvNonUniform, ChangeDegree",
        "Points: *PointsOn~PointsOff, InsertKnot, RemoveKnot~RemoveMultiKnot, InsertControlPoint, Weight, EndBulge, EditPtOn~InsertEditPoint",
        "Combine: *CurveBoolean, PlanarUnion, PlanarDifference, PlanarIntersection",
        "Check: *CurvatureGraph~CurvatureGraphOff, GCon, ShowDir~ShowDirOff, MatchCrvDir",
        "Move and join: Join, Explode~ExtractSrf, Trim~Untrim, Split~SplitByPlane, Move, Copy, Rotate~Rotate3D, Scale~Scale1D, Mirror"}},
      {"Surface", "Surface Tools",
       {"Change a surface: *FilletSrf, *BlendSrf, *OffsetSrf, *Trim, *Split, *ExtendSrf, *MatchSrf, ChamferSrf, MergeSrf, ConnectSrf, Untrim~UntrimAll, ShrinkTrimmedSrf, SplitFace, SplitEdge, MergeEdge, JoinEdge~UnjoinEdge, SrfSeam",
        "Rebuild: *Rebuild, *RebuildUV, RebuildEdges, ChangeDegree, InsertKnot, InsertControlPoint, MoveUVN, PointsOn~PointsOff",
        "Flatten: *UnrollSrf, Squish, Smash, Flip",
        "Check: *Zebra~ZebraOff, *EMap~EMapOff, CurvatureAnalysis~CurvatureAnalysisOff, EdgeContinuity",
        "Move and join: Join, Explode~ExtractSrf, Move, Copy, Rotate~Rotate3D, Scale~Scale1D"}},
      {"Solid", "Solid Tools",
       {"Combine: *BooleanUnion, *BooleanDifference, *BooleanIntersection, *BooleanSplit, Boolean2Objects, CreateSolid, Cap",
        "Edges and faces: *FilletEdge, *ChamferEdge, *Shell, BlendEdge, ExtractSrf, MoveFace~PushPull, MergeCoplanarFace~MergeAllCoplanarFaces, WireCut, SplitByPlane, Boss~Rib",
        "Holes: *RoundHole, *MakeHole, PlaceHole, RevolvedHole, MoveHole, CopyHole, RotateHole, MirrorHole, ArrayHole, ArrayHolePolar, UntrimHoles",
        "Move and join: Join, Explode~ExtractSrf, Trim~Untrim, Split~SplitByPlane, Move, Copy, Rotate~Rotate3D, Scale~Scale1D"}},
      {"Push Pull", "Push Pull",
       {"Files: *Import, *Open, Export",
        "Group: *Block, *Group~Ungroup, Insert",
        "Show: *Layer~LayerStateManager, Materials, Properties",
        "Measure: *Dim, Distance, AddGuide~RemoveGuide, ClippingPlane",
        "View: *Zoom Extents~Zoom All, SetView Top, Isometric, SetView Perspective"}},
      {"SubD", "SubD Tools",
       {"Change a SubD: *ExtrudeSubD, *Inset, *Bevel, *InsertEdge~SubDExpandEdges, *Bridge, InsertPoint, SubDivide, Slide, Fill, Stitch, DeleteFaces, OffsetSubD, RepairSubD",
        "Edges: *Crease~RemoveCrease, *Reflect~RemoveSymmetry, SubDDisplayToggle",
        "Pick: *SubDFaceEdgeVertexToggle, SelEdgeLoop~SelEdgeRing, SelFaceLoop~SelFacesToBoundary, SelSubD, PointsOn~PointsOff",
        "Turn into: *ToNURBS, QuadRemesh",
        "Move and join: Join, Explode~ExtractSrf, Move, Copy, Rotate~Rotate3D, Scale~Scale1D"}},
      {"Mesh", "Mesh Tools",
       {"Combine: *MeshBooleanUnion, *MeshBooleanDifference, MeshBooleanIntersection, MeshBooleanSplit, MeshSplit~SplitMeshWithCurve, MeshTrim, OffsetMesh",
        "Repair: *MeshRepair~Check, *FillMeshHoles~FillMeshHole, MatchMeshEdge, UnifyMeshNormals~Flip, Weld~WeldEdge, Unweld~UnweldEdge",
        "Faces and edges: *ReduceMesh, TriangulateMesh~QuadrangulateMesh, SwapMeshEdge, SplitMeshEdge, CollapseMeshEdge~CollapseMeshFace, ExtractMeshFaces~DeleteMeshFaces, ExtractConnectedMeshFaces, MeshOutline, MeshToNURB, PolygonCount",
        "Sculpt: *Sculpt~SculptCancel, SculptBrush Standard, SculptBrush Clay~SculptBrush ClayBuildup, SculptBrush Move~SculptBrush SnakeHook, SculptBrush Smooth, SculptBrush Inflate~SculptBrush Pinch, "
        "SculptBrush DamStandard~SculptBrush Crease, SculptBrush Flatten~SculptBrush hPolish, SculptBrush TrimDynamic, SculptBrush Layer~SculptBrush Nudge, SculptBrush Mask, Sculptris, DynaMesh, ZRemesher, DecimationMaster, DivideMesh",
        "Turn into: *ReverseEngineer"}},
      {"Wrap", "Wrap",
       {"By itself: *AutoSurface",
        "Prepare the mesh: *MeshDoctor, FillMeshHoles~FillMeshHole, ReduceMesh, UnifyMeshNormals~Flip, ShrinkWrap, PolygonCount",
        "Stage by stage: *DetectContours, *ConstructPatches, *ConstructGrids, *FitSurfaces",
        "Machined parts: *ExactSurface",
        "Check: *SurfaceDeviation, Zebra~ZebraOff, EdgeContinuity, Check, CurvatureAnalysis~CurvatureAnalysisOff, ShowEdges~ShowEdgesOff",
        "Send out: *Export"}},
      {"Transform", "Transform",
       {"Move and size: *Move, *Copy, *Rotate~Rotate3D, *Scale, *Mirror, Scale2D, Scale1D, ScaleNU, BoxEdit, Stretch, SoftMove",
        "Place: *Orient, *Align, Orient3Pt, OrientOnSrf, OrientOnCrv, OrientCrvToEdge, RemapCPlane, Distribute, SetPt, ProjectToCPlane",
        "Repeat: *Array, *ArrayPolar, ArrayLinear, ArrayCrv, ArraySrf, ArrayCrvOnSrf",
        "Bend and flow: *Bend, *Twist, Taper, Shear, CageEdit~ReleaseFromCage, Maelstrom, Flow, FlowAlongSrf, Splop, Smooth"}},
      {"Annotate", "Drafting",
       {"Text: *SetText, *FindText, ScaleTextHeight, ConvertDots, AnnotationStyles, MatchAnnotation",
        "Dimensions: *Dim, DimMoveText~DimRecenterText, DimRemoveOverrides~SelDimOverride, Arrowhead",
        "Hatch: *HatchEdit, HatchBase",
        "Drawings: *SectionZ, *ProjectToCPlane, FlatProfile, DetailScale, DetailLock~DetailUnlock, LayoutProperties, Print"}},
      {"Analyze", "Analyze",
       {"Measure: *Distance, *Length, *Area, *Volume, Angle, Radius~Diameter, BoundingBox, AreaCentroid, VolumeCentroid, EvaluatePt",
        "Shape: *Zebra~ZebraOff, *CurvatureGraph~CurvatureGraphOff, Curvature, CurvatureAnalysis~CurvatureAnalysisOff, EMap~EMapOff, DraftAngleAnalysis~DraftAngleAnalysisOff, CrvDeviation",
        "Edges: *ShowEdges~ShowEdgesOff, ShowDir~ShowDirOff",
        "Objects: *Check, *What, List, SelBadObjects"}},
      {"View", "Set View",
       {"Move the view: *Zoom Extents~Zoom All, *Zoom Selected, *Zoom Window~Zoom Target, Pan, RotateView, UndoView~RedoView",
        "Set view: *SetView Top, *SetView Front, *SetView Right~SetView Perspective, SetView Bottom, SetView Back, SetView Left, SetView Perspective, Isometric, Plan, Parallel~Perspective, ZoomLens, Camera, NamedView, MoveTargetToObjects",
        "Scenes: *Scenes, *Scene Save, Scene Previous, Scene Next, Scene Play",
        "Display: *SetDisplayMode Wireframe, *SetDisplayMode Shaded, *SetDisplayMode Rendered, SetDisplayMode Ghosted, SetDisplayMode XRay, Grid, Crosshair, ShowDir~ShowDirOff, ShowEnds~ShowEndsOff, ShowEdges~ShowEdgesOff, Fullscreen, ViewCaptureToFile",
        "Work plane: *CPlaneOrigin~CPlane View, CPlaneElevation, CPlaneObject, CPlane3Pt, CPlane View, CPlane, CopyCPlaneToAll, SnapSize~Snap",
        "Viewports: *4View~3View, MaxViewport, SplitViewportVertical~SplitViewportHorizontal, NewViewport~NewFloatingViewport, CloseViewport, NextViewport~PrevViewport, LockViewport, SynchronizeViews",
        "Cut through: *ClippingPlane, EnableClippingPlane~DisableClippingPlane, ClippingSections",
        "Pages: *Layout~Layouts, Detail~FromDetail, DetailScale, DetailLock~DetailUnlock, LayoutProperties, PreviousPage, NextPage, Print, Sheet, TitleBlock, ExportPDF"}},
      {"Render", "Render Tools",
       {"Render: *Render~RenderPreview, RenderWindow~RenderInWindow, RenderArctic, RenderSettings, SetDisplayMode Rendered~SetDisplayMode Shaded, PlayAnimation~RecordAnimation, ViewCaptureToFile",
        "Light: *Lights~SelLight, EditLightByLooking",
        "Materials: *Materials~Libraries, *AssignMaterial~MaterialByLayer, AssignMaterialToFaces~RemoveFaceMaterials, AssignMaterialToLayer, AssignTexture, ApplyDecal~RemoveDecal, SelMaterialName~SelRenderColor",
        "Texture mapping: *ApplyBoxMapping, ApplyPlanarMapping, ApplyCylindricalMapping, ApplySphericalMapping, ApplySurfaceMapping~ApplyCustomMapping, Unwrap~PackTextures, UVEditor, MappingWidget~MappingWidgetOff, "
        "GrainDirection~ApplyOcsMapping, MatchMapping, RemoveMappingChannel"}},
  };
  static const std::vector<Tab> building = {
      {"BIM", "BIM",
       {"Levels: *CurrentLevel, *Level, SectionZ, SplitByPlane",
        "Data: *IfcClass, *Material, SetUserText, Schedule",
        "Measure: *Area, *Volume",
        "Send: *ExportIFC, *SendToLapin",
        "Move and join: Join, Explode~ExtractSrf, Trim~Untrim, Split~SplitByPlane, Move, Copy, Rotate~Rotate3D, Scale~Scale1D"}},
  };
  return bim ? building : model;
}

// The Structural screen's tabs, named and ordered as Tekla's ribbon is: Steel, Edit, View, Drawings & reports, Manage.
const std::vector<Tab>& structuralTabs() {
  static const std::vector<Tab> t = {
      {"Steel", "Steel",
       {"Members: *SteelColumn, *SteelBeam, *SteelPlate, SteelBrace, SteelPolyBeam, SteelGrid, SteelLine",
        "Bolts and welds: *SteelBolt, *SteelWeld",
        "Connections: *SteelConnect 144, *SteelConnect 146, *SteelConnect 141, *SteelDetail 1004, SteelConnect 142, SteelConnect 77, SteelConnect 40, "
        "SteelConnect 11, SteelDetail 1003, SteelDetail 1002, SteelConnect, SteelDetail, SteelAutoConnect, SteelComponents, SteelExplode",
        "Detailing: *SteelMakeAssembly, SteelChamfer, SteelRemoveCuts, SteelSwapEnds"}},
      {"Edit", "Edit",
       {"Cuts and fittings: *SteelPolygonCut, *SteelLineCut, *SteelPartCut, *SteelFit, SteelSplit, SteelCombine",
        "Change: *Move, *Copy, *SteelModify, Rotate~Rotate3D, Mirror, Array~ArrayPolar, Delete, Undo~Redo",
        "Select: *SelAll~SelNone, Invert, SelLast, SelPrev, SelName",
        "Show and hide: *Hide~Show, *Isolate~Unisolate, ShowSelected, Lock~Unlock",
        "Measure: *Distance, Angle, Area, Volume"}},
      {"View", "View",
       {"Move the view: *Zoom Extents~Zoom All, *Zoom Selected, Zoom Window, UndoView~RedoView",
        "Set view: *SetView Perspective, *SetView Top, SetView Front, SetView Right, SetView Left, SetView Back, Isometric, 4View",
        "Display: *SetDisplayMode Shaded, SetDisplayMode Wireframe, SetDisplayMode Ghosted, Grid, ClippingPlane, Layer",
        "Work plane: *CPlane3Pt, CPlaneObject, CPlaneElevation, CPlane View"}},
      {"Drawings & reports", "Drawings & reports",
       {"Numbering: *NumberModified, NumberPreview, ChangeNumber, NumberingSettings, ClearNumbers",
        "Drawings: *SteelCreateDrawings, *SteelDrawings, SteelExportDrawings, SteelIssueDrawings, SteelDeleteDrawings",
        "Cutting files and lists: *ExportNC, *SteelReport, ExportPlateDXF, ExportIFC"}},
      {"Manage", "Manage",
       {"File: *New, *Open~Import, Save~SaveAs, Export",
        "Model: *SteelComponents, Properties",
        "Help: *AiAssistant, Help"}},
  };
  return t;
}

std::string trimmed(const std::string& s) {
  const auto a = s.find_first_not_of(' '), z = s.find_last_not_of(' ');
  return a == std::string::npos ? "" : s.substr(a, z - a + 1);
}

// Names that the rule below would not find.
const std::unordered_map<std::string, const char*>& names() {
  static const std::unordered_map<std::string, const char*> m = {
#include "ribbon_names.inc"
  };
  return m;
}

bool starts(const std::string& s, const std::string& with) { return s.rfind(with, 0) == 0; }
bool ends(const std::string& s, const std::string& with) { return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0; }

// "ExtractMeshFaces" is "Extract mesh faces".
std::string spoken(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = (unsigned char)s[i], before = i ? (unsigned char)s[i - 1] : 0, after = i + 1 < s.size() ? (unsigned char)s[i + 1] : 0;
    const bool up = std::isupper(c) != 0, word = i && up && (!std::isupper(before) || (std::islower(after) != 0));
    if (word && !out.empty() && out.back() != ' ') out += ' ';
    out += up && i && !std::isupper(after) && !std::isupper(before) ? char(std::tolower(c)) : char(c);
  }
  return out;
}

}  // namespace

std::string toolName(const std::string& line, const std::string& bar) {
  if (auto i = names().find(bar + "/" + line); i != names().end()) return i->second;
  // On a tab for one kind of thing its tools need not say which: "Box" and not "SubD box".
  std::string s = line;
  const std::string tab = starts(bar, "Make ") ? bar.substr(5) : bar;
  for (const auto& [on, word] : {std::pair<const char*, const char*>{"SubD", "SubD"}, {"Mesh", "Mesh"}, {"SubD Tools", "SubD"}, {"Mesh Tools", "Mesh"}, {"Meshes", "Mesh"}})
    if (tab == on && s.size() > std::string(word).size()) {
      if (starts(s, word) && std::isupper((unsigned char)s[std::string(word).size()])) s = s.substr(std::string(word).size());
      else if (ends(s, word)) s = s.substr(0, s.size() - std::string(word).size());
      if (s != line) {
        if (auto i = names().find(bar + "/" + s); i != names().end()) return i->second;
        break;
      }
    }
  if (auto i = names().find(s); i != names().end()) return i->second;
  if (auto i = names().find(line); i != names().end()) return i->second;
  if (starts(s, "SculptBrush ")) return s.substr(12);
  if (starts(s, "SetView ")) return s.substr(8);
  return spoken(s);
}

namespace {
std::vector<Toolbar> built(const std::vector<Tab>& list, const Toolbar* main) {
  std::vector<Toolbar> out;
  for (auto& t : list) {
    Toolbar b;
    b.name = t.name;
    for (const std::string g : t.groups) {
      const auto cut = g.find(": ");
      Tool head;
      head.left = "|", head.tip = g.substr(0, cut);
      b.tools.push_back(head);
      for (std::size_t at = cut + 2; at < g.size();) {
        const auto end = std::min(g.find(',', at), g.size());
        std::string one = trimmed(g.substr(at, end - at));
        at = end + 1;
        Tool k;
        const bool kin = ends(one, "+");
        if (kin) one.pop_back();
        if (starts(one, "*")) k.big = true, one.erase(0, 1);
        const auto right = one.find('~');
        k.left = one.substr(0, right);
        if (right != std::string::npos) k.right = one.substr(right + 1);
        if (kin && main)
          for (auto& s : main->tools)
            if (s.left == k.left) k.more = s.more;
        b.tools.push_back(std::move(k));
      }
    }
    out.push_back(std::move(b));
  }
  return out;
}
}  // namespace

std::vector<Toolbar> ribbonBars(bool bim, const Toolbar* main) { return built(tabs(bim), main); }
std::vector<Toolbar> structuralRibbon(const Toolbar* main) { return built(structuralTabs(), main); }

std::string ribbonTab(const std::string& classic) {
  static const std::unordered_map<std::string, const char*> also = {{"CPlanes", "View"}, {"Display", "View"}, {"Viewport Layout", "View"}, {"Select", "Home"}, {"Visibility", "Home"}, {"Sculpt", "Mesh"}};
  if (auto i = also.find(classic); i != also.end()) return i->second;
  for (bool bim : {false, true})
    for (auto& t : tabs(bim))
      if (classic == t.classic) return t.name;
  for (auto& t : structuralTabs())
    if (classic == t.name) return t.name;
  return "";
}

}  // namespace ak::app
