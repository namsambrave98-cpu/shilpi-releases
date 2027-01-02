// The frame round the views on the Model screen, arranged as Rhino's documentation describes
// its window: menus, command line, toolbar tabs, tools on the left with flyouts, viewports
// with title menus and tabs, panels on the right, object snaps and a status bar. The icons
// are Akriti's own (icons3d.cpp).
//
// The toolbars are in toolbars.cpp. To add a panel: add a tab in sidePanel().
#include "app.hpp"
#include "ai_screen.hpp"
#include "icons3d.hpp"
#include "layers_panel.hpp"
#include "materials_panel.hpp"
#include "layout_view.hpp"

#include <akriti/ai/toolbox.hpp>
#include <akriti/annotation.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>

#include <GLFW/glfw3.h>
#include <akriti/steel/keys.hpp>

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

// Changed where a picture begins: in the middle of one, colours put aside by the part
// being drawn would come back over the new ones.
void App::toggleHistory() {
  // While a command runs, the click is about that command, as in Rhino: typing into it would put
  // words into what it is asking for.
  if (session_.status() == CommandSession::Status::Collecting) {
    history::setRecording(!history::recording());
    print(std::string("History: recording ") + (history::recording() ? "on" : "off"));
    return;
  }
  runCommandLine(history::recording() ? "History No Yes" : "History Yes Yes");
}

void App::applyTheme(bool light) { themeDue_ = light; }

// Glass is for the screens with panels round a drawing.
Look App::look() const {
  if (sketchOn_ || (persona_ == Persona::Bim && lapinOn()) || (persona_ == Persona::Draft && draft_->nesting())) return Look::Plain;
  return Look(look_);
}

void App::changeTheme(bool light) {
  baseTheme(light);
  lookShown_ = look();
  ImGuiStyle& st = ImGui::GetStyle();
  static const ImVec2 usual{st.WindowRounding, st.PopupRounding};
  st.WindowRounding = usual.x, st.PopupRounding = usual.y;
  if (lookShown_ == Look::Plain) return;
  // What is behind shows through the grounds; letters, icons and marks stay as they are.
  const float a = lookSolid(lookShown_, light), u = uiPx();
  const auto thin = [&](float k, std::initializer_list<int> which) { for (int c : which) st.Colors[c].w *= k; };
  thin(a, {ImGuiCol_WindowBg, ImGuiCol_MenuBarBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed, ImGuiCol_ScrollbarBg, ImGuiCol_TableHeaderBg});
  thin(a * 0.6f, {ImGuiCol_ChildBg});                      // these lie on a window's own ground
  thin(0.75f, {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_Button, ImGuiCol_Tab, ImGuiCol_TabSelected});
  thin(std::min(1.f, a + 0.3f), {ImGuiCol_PopupBg});       // lists are read quickly
  st.WindowRounding = 10 * u, st.PopupRounding = 8 * u;
}

void App::baseTheme(bool light) {
  static const ImGuiStyle dark = ImGui::GetStyle();  // as set up at the start
  ImGuiStyle& st = ImGui::GetStyle();
  std::copy(std::begin(dark.Colors), std::end(dark.Colors), std::begin(st.Colors));
  st.FrameBorderSize = light ? 1.0f : dark.FrameBorderSize;      // white boxes on a light ground need an edge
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
  // On the Structural screen its own keys stand in front, and theirs are not offered for anything else.
  const bool steel = persona_ == Persona::Structural;
  if (steel)
    for (const steel::Key& k : steel::keys())
      if (!keyOverrides_.count(k.chord) && lower(k.command) == lower(command)) return k.chord;
  for (auto& s : shortcuts())
    if (lower(s.command) == lower(command) && !(steel && !keyOverrides_.count(s.chord) && steel::keyFor(s.chord))) return s.chord;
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
    list({"New", "Open", "New window=NewWindow", "-", "Save", "Save as...=SaveAs", "Save the next number=IncrementalSave", "Save a copy...=SaveACopy", "Save as template=SaveAsTemplate", "Revert", "Notes", "-", "Import...=Import"});
    if (ImGui::MenuItem("Export selected...", nullptr, false, !doc_.selection().empty())) exportDialog(true);
    if (ImGui::MenuItem("Export all...")) exportDialog(false);
    list({"Export IFC=ExportIFC", "Send to BIM=SendToLapin", "Make BIM element=MakeBimElement", "Update linked BIM=BimUpdate", "BIM background layers=BimBackground", "Export PDF=ExportPDF", "-", "Document properties=DocumentProperties", "-"});
    if (ImGui::MenuItem("Print...", "Ctrl+P")) layoutsUi_->command("Print");
    ImGui::Separator();
    menuCommand("Exit", "Exit");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    const bool brush = sculpting();   // the sculpt has steps of its own
    menuCommand(("Undo " + (brush ? "" : doc_.undoLabel()) + "##u").c_str(), "Undo", false, brush || doc_.canUndo());
    menuCommand(("Redo " + (brush ? "" : doc_.redoLabel()) + "##r").c_str(), "Redo", false, brush || doc_.canRedo());
    ImGui::Separator();
    const bool sel = !doc_.selection().empty();
    menuCommand("Cut", "Cut", false, sel);
    menuCommand("Copy", "CopyToClipboard", false, sel);
    menuCommand("Paste", "Paste", false, !clipboard_.empty());
    menuCommand("Delete", "Delete", false, sel || !subSel_.empty() || !cpSel_.empty());
    ImGui::Separator();
    list({"Select objects>", "All objects=SelAll", "None=SelNone", "Invert", "Previous selection=SelPrev",
          "Last created=SelLast", "-", "Points=SelPt", "Curves=SelCrv", "Open curves=SelOpenCrv", "Closed curves=SelClosedCrv",
          "Surfaces=SelSrf", "Polysurfaces=SelPolysrf", "Text=SelText", "Dimensions=SelDim", "Duplicates=SelDup", "-",
          "By layer=SelLayer", "By colour=SelColor", "By material=SelMaterialName", "By name=SelName", "By group=SelGroup", "Chain of curves=SelChain",
          "Boundary=SelBoundary", "By linetype=SelLinetype", "With history=SelObjectsWithHistory", "-", "Lasso", "Circle=SelCircular", "Fence=SelFence", "Brush=SelBrush", "Inside a pipe=SelVolumePipe", "-", "Saved selections=NamedSelections", "<", "Control points>", "Control points on=PointsOn", "Edit points on=EditPtOn", "Corners of solids on=SolidPtOn", "Control points off=PointsOff", "-",
          "InsertKnot", "RemoveKnot", "RemoveMultiKnot", "InsertKink", "InsertControlPoint",
          "RemoveControlPoint", "InsertEditPoint", "Edit weight=Weight", "MoveUVN", "Move seam=CrvSeam", "Move surface seam=SrfSeam", "<", "Visibility>", "Hide",
          "Show", "ShowSelected", "HideSwap", "-", "Lock", "Unlock", "UnlockSelected", "LockSwap", "-", "Isolate", "Unisolate",
          "<", "Groups>", "Group", "Ungroup", "UngroupAll", "AddToGroup", "RemoveFromGroup", "SetGroupName", "<", "Blocks>", "Make block=Block", "Insert", "Block manager=BlockManager", "Make family=MakeFamily", "Edit family=EditFamily", "Place family in BIM=PlaceFamily", "-", "Edit in place=BlockEdit", "ReplaceBlock", "AddObjectsToBlock", "CreateUniqueBlock",
          "Reset scale=BlockResetScale", "ExplodeBlock", "UpdateLinkedBlocks", "-", "Text to attribute=ConvertTextToBlockAttribute", "Add missing attributes=AddMissingBlockAttributeKeys", "-", "Select blocks=SelBlockInstance", "Select by name=SelBlockInstanceNamed", "Select mirrored=SelMirroredBlocks", "-", "Purge", "<", "Layers>",
          "Layers window=Layer", "Layer states=LayerStateManager", "OneLayerOn", "OneLayerOff", "LayerBook", "MatchLayer", "Change object layer=ChangeLayer", "CopyToLayer", "<",
          "-", "Join", "Explode", "Trim", "Split", "Rebuild", "ChangeDegree", "-", "Draw order>", "Bring to front=BringToFront", "Bring forward=BringForward", "Send backward=SendBackward", "Send to back=SendToBack", "Clear draw order=ClearDrawOrder", "<", "Undo selected only=UndoSelected", "Match properties=MatchProperties",
          "Object properties=Properties"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    menuCommand("Push Pull mode", "PushPullMode", pushPulling());
    ImGui::Separator();
    list({"Pan", "Rotate=RotateView", "Zoom>", "Window=Zoom Window", "Extents=Zoom Extents", "Extents, all views=Zoom All",
          "Selected=Zoom Selected", "Target=Zoom Target", "In=Zoom In", "Out=Zoom Out", "Lens length=ZoomLens", "<", "-",
          "Set view>", "Top=SetView Top", "Bottom=SetView Bottom", "Left=SetView Left", "Right=SetView Right",
          "Front=SetView Front", "Back=SetView Back", "Perspective=SetView Perspective", "-", "Isometric", "Plan", "-",
          "Scenes", "Named views=NamedView", "Snapshots", "Named positions=NamedPosition", "Tilt=TiltView", "Walk with the arrow keys=WalkAbout", "Turntable", "Undo view change=UndoView", "Redo view change=RedoView", "<", "Set CPlane>",
          "Origin=CPlaneOrigin", "Elevation=CPlaneElevation", "To object=CPlaneObject", "3 points=CPlane3Pt",
          "From view=CPlane View", "Same in all views=CopyCPlaneToAll", "-", "Named construction planes=NamedCPlane", "Moves with an object=MPlane", "Follows the selection=AutoAlignCPlane", "<", "Guides>", "Add guide=AddGuide", "Remove guide=RemoveGuide", "SmartTrack", "<", "Viewport layout>", "4 viewports=4View", "3 viewports=3View", "Split top and bottom=SplitViewportHorizontal", "Split side by side=SplitViewportVertical", "New viewport=NewViewport", "New viewport window=NewFloatingViewport", "Into its own window or back=ToggleFloatingViewport", "Close viewport=CloseViewport", "-",
          "Maximise or restore=MaxViewport", "Next=NextViewport", "Lock this view=LockViewport",
          "Line up parallel views=SynchronizeViews", "Swap two views=SwapView", "<", "Display quality>", "Jagged (faster)=DisplayQuality Jagged", "Normal=DisplayQuality Normal", "Smooth (slower)=DisplayQuality Smooth", "Custom...=DisplayQuality", "For picked objects...=ObjectDisplayQuality", "<", "Picture behind the view>", "Place=BackgroundBitmap", "Turn the camera to it=PerspectiveMatch", "Take it away=BackgroundBitmap Remove", "<", "Clipping>", "ClippingPlane", "Look at a section=ViewClippingSections", "Extract sections=ExtractClippingSections", "Extract slices=ExtractClippingSlices", "Section drawings=ClippingDrawings", "Update section drawings=UpdateClippingDrawings", "<", "Object display mode=SetObjectDisplayMode", "Picture", "Capture to file=ViewCaptureToFile", "Capture to clipboard=ViewCaptureToClipboard", "Sketch on this view=SketchOnView", "Picture of the window=ScreenCaptureToFile", "Viewport properties=ViewportProperties", "-"});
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
          "Catenary", "Handle curve=HandleCurve", "Shortest path on surface=ShortPath", "<",
          "Circle>", "Centre and radius=Circle", "Two points=Circle 2Point", "Three points=Circle 3Point", "Standing upright=Circle Vertical", "Through points=Circle FitPoints", "<", "Arc", "Ellipse>", "From centre=Ellipse", "By diameter=Ellipse Diameter", "From a corner=Ellipse Corner", "From foci=Ellipse FromFoci", "<", "Rectangle>", "Two corners=Rectangle", "Three points=Rectangle 3Point", "From centre=Rectangle Center", "Standing upright=Rectangle Vertical", "From the middle of an edge=Rectangle EdgeMidpoint", "Rounded corners=Rectangle Rounded", "<", "Polygon>", "From centre=Polygon", "By one edge=Polygon Edge", "Star=Polygon Star", "<", "-", "Extend curve=Extend",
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
          "Whole object>", "Offset=OffsetSubD", "Symmetry=Reflect", "Radial symmetry=Radiate", "Radial symmetry from faces=RadiateFind", "Remove symmetry=RemoveSymmetry", "Repair=RepairSubD", "Divide along creases=DivideAlongCreases", "Smooth or flat display=SubDDisplayToggle", "<",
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
  if (ImGui::BeginMenu("Drafting")) {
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
    ImGui::Separator();
    layoutsUi_->menu();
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
      toggleHistory();
    if (ImGui::MenuItem("New dimensions follow objects", nullptr, annotation::tying())) runCommandLine(annotation::tying() ? "DimensionsFollow No" : "DimensionsFollow Yes");
    list({"Update history now=HistoryUpdate", "-", "Command history=CommandHistory", "Keyboard shortcuts=KeyboardShortcuts", "Macros", "Calculator=Calc",
          "Gumball alignment=GumballAlignment", "Grid snap spacing=SnapSize", "Ortho angle=OrthoAngle", "Nudge step=NudgeStep"});
    ImGui::Separator();
    if (ImGui::MenuItem("Toolbars...")) optionsAt("Toolbars");
    if (ImGui::MenuItem("Aliases...")) optionsAt("Aliases");
    if (ImGui::MenuItem("Connect AI apps...")) runCommandLine("ConnectAI");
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
    if (ImGui::MenuItem(AK_APP_NAME " nodes", nullptr, showNodes_)) showNodes_ = !showNodes_;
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
          "To the layers of objects=RenderAssignMaterialToLayersOfObjects", "-", "Objects go by layer=MaterialByLayer", "Parts go by their block=MaterialByParent",
          "Faces go by object=RemoveFaceMaterials", "<", "Assign texture=AssignTexture", "Decals>", "Stick a picture on=ApplyDecal", "Change one=EditDecal", "Take off=RemoveDecal", "<", "Material tools>",
          "From a set of pictures=MaterialFromPictures", "Two-sided=DoubleSidedMaterial", "Blend of two=BlendMaterials", "-",
          "Merge identical=RenderMergeIdenticalMaterials", "Match display colour=SynchronizeRenderColors",
          "List pictures=RenderReportImageFiles", "List missing pictures=RenderReportMissingImageFiles",
          "Read pictures again=RefreshAllTextures", "Replace a picture=ReplacePicture", "Delete unused=DeleteUnusedMaterials", "-", "Save a material=ExportMaterial", "Open a material=ImportMaterial", "<", "-",
          "Texture mapping>", "Planar=ApplyPlanarMapping", "Box=ApplyBoxMapping", "Cylindrical=ApplyCylindricalMapping",
          "Spherical=ApplySphericalMapping", "Surface=ApplySurfaceMapping", "Custom=ApplyCustomMapping", "-", "Unwrap",
          "UV editor=UVEditor", "Pack faces=PackTextures", "Unpack faces=UnpackTextures", "-", "Show handles=MappingWidget",
          "Hide handles=MappingWidgetOff", "Edit by numbers=EditMapping", "Match=MatchMapping", "Remove=RemoveMappingChannel", "-",
          "Turn the grain=GrainDirection", "Set part axes=ApplyOcsMapping", "<", "-", "Capture to file=ViewCaptureToFile"});
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Window")) {
    // The files open in this window: the 2D screen has a tab for each, here they are for the others.
    if (const auto open = draft_->drawings(); open.size() > 1) {
      std::uint64_t to = 0;
      for (auto key : open)
        if (const Drawing* k = draft_->find(key)) {
          ImGui::PushID(int(key));
          if (ImGui::MenuItem((k->name + (projectDirty(key) ? " *" : "")).c_str(), nullptr, key == project_) && key != project_) to = key;
          ImGui::PopID();
        }
      if (to) showProject(to);
      ImGui::Separator();
    }
    if (ImGui::BeginMenu("Panels")) {
      for (auto& n : panelNames())
        if (ImGui::MenuItem(n.c_str(), nullptr, panelShown(n))) showPanel(n);
      ImGui::Separator();
      menuCommand("Material library", "Libraries");
      menuCommand("UV editor", "UVEditor");
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Toolbars")) {
      toolbarTicks();
      ImGui::Separator();
      ImGui::MenuItem("Left side follows the tab", nullptr, &bars().follow);
      if (ImGui::MenuItem("Ribbon with names", nullptr, named_)) namedLayout(!named_);
      if (ImGui::MenuItem("Change them...")) optionsAt("Toolbars");
      menuCommand("Back as they were", "ToolbarReset");
      ImGui::EndMenu();
    }
    list({"4 viewports=4View", "3 viewports=3View", "Maximize or restore=MaxViewport", "-"});
    if (ImGui::MenuItem("Tools on the left", nullptr, &leftBar_)) savePrefs();
    if (ImGui::MenuItem("Panels on the right", nullptr, &rightBar_)) savePrefs();
    if (ImGui::MenuItem("Object snap and filter bar", nullptr, &snapBar_)) savePrefs();
    ImGui::Separator();
    menuCommand("Window layouts", "WindowLayout");
    menuCommand("Command history", "CommandHistory");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    menuCommand("Command help", "Help");
    menuCommand("Keyboard shortcuts", "KeyboardShortcuts");
    ImGui::Separator();
    if (ImGui::MenuItem("Example nodes: drilled panel")) loadDemoGraph();
    if (ImGui::MenuItem("Example nodes: data trees")) loadTreeDemoGraph();
    ImGui::Separator();
    if (ImGui::MenuItem("Check for updates...")) updates_.open();
    if (ImGui::MenuItem("About " AK_APP_NAME)) showAbout_ = true;
    ImGui::EndMenu();
  }
  screenTabs(true);
  ImGui::EndMainMenuBar();
}

// The screens, at the right end as on the Draft screen, with the way to sketch over the view.
void App::screenTabs(bool withGear) {
  const char* labels[5] = {"Draft 2D", "Model 3D", "Structural", "BIM", "Sketch"};
  const Persona who[4] = {Persona::Draft, Persona::Model, Persona::Structural, Persona::Bim};
  const char* freeze = "Sketch on view";
  float w = 0;
  for (auto* l : labels) w += ImGui::CalcTextSize(l).x + 26 * uiPx();
  if (!sketchOn_) w += ImGui::CalcTextSize(freeze).x + 30 * uiPx() + ImGui::GetFrameHeight();
  const float gear = ImGui::GetFrameHeight(), left = ImGui::GetWindowWidth() - w - gear - 14 * uiPx();
  const bool room = ImGui::GetCursorPosX() < left;                 // a narrow window leaves the gear out
  ImGui::SameLine(room ? left : left + gear + 6 * uiPx());
  if (room) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (!withGear) ImGui::Dummy({gear, gear});
    else if (ImGui::InvisibleButton("##options", {gear, gear})) optionsAt("");
    if (withGear) {
      if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(p, {p.x + gear, p.y + gear}, themed(ImGuiCol_ButtonHovered), 4 * uiPx()), ImGui::SetTooltip("Options: settings, keys, short names, toolbars");
      drawIcon3d(ImGui::GetWindowDrawList(), "Options", {p.x + gear * 0.14f, p.y + gear * 0.14f}, gear * 0.72f, themed(ImGuiCol_Text), iconAccent());
    }
    ImGui::SameLine(0, 8 * uiPx());
  }
  if (!sketchOn_) {
    if (ImGui::SmallButton(freeze)) sketchOnView();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Freeze this view and draw over it in Sketch");
    ImGui::SameLine(0, 1 * uiPx());
    if (ImGui::ArrowButton("##grab", ImGuiDir_Down)) grabMenu_ = true, grabAt_ = {ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y};
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Choose the size, the view or a frame to freeze");
    ImGui::SameLine(0, 16 * uiPx());
  }
  for (int i = 0; i < 5; ++i) {
    const bool on = i == 4 ? sketchOn_ : !sketchOn_ && persona_ == who[i];
    if (on) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1));
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    const bool hit = ImGui::SmallButton(labels[i]);
    if (on) ImGui::PopStyleColor(2);
    if (hit) i == 4 ? openSketch() : changeScreen(who[i]);
    ImGui::SameLine(0, 8 * uiPx());
  }
}

// ---- viewports: titles, tabs, axes ----------------------------------------------------------------

void App::drawAxisIcon(const ViewPanel& v, ImDrawList* dl, ImVec2 corner) const {
  const float u = uiPx(), len = 20 * u;
  ImVec2 o{corner.x + 30 * u, corner.y - 30 * u};
  const Vec3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const ImU32 col[3] = {ink(prefs_.colIconX), ink(prefs_.colIconY), ink(prefs_.colIconZ)};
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
  const bool toggle = prefs_.clickMaximize ? ImGui::IsMouseReleased(ImGuiMouseButton_Left) : ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  if (modelView(index) && hot && !arrow && toggle) maximized_ = maximized_ < 0 ? index : -1;
  if (hot && (ImGui::IsMouseReleased(ImGuiMouseButton_Right) || (arrow && ImGui::IsMouseReleased(ImGuiMouseButton_Left)))) {
    activeView_ = index;
    ImGui::OpenPopup("viewmenu");
  }
  if (menuWanted_ == index) {  // the right button was held in the view: the menu comes to the mouse
    menuWanted_ = -1;
    ImGui::OpenPopup("viewmenu");
    ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Appearing);
  } else {
    ImGui::SetNextWindowPos({p.x, p.y + box.y + 2 * u}, ImGuiCond_Appearing);
  }
  if (!ImGui::BeginPopup("viewmenu")) return;
  auto& o = v.opt;
  if (persona_ == Persona::Structural) {
    // As in Tekla, what is running can be stopped from the top of this menu.
    const bool running = session_.status() == CommandSession::Status::Collecting;
    if (running && ImGui::MenuItem("Interrupt", "Esc")) session_.cancel();
    if (running && ImGui::MenuItem("Finish picking", "Enter")) session_.enter();
    if (!running && !lastRun_.empty() && ImGui::MenuItem(("Repeat " + lastRun_).c_str(), "Enter")) repeatLast();
    if (!running) steelViewsMenu();
    if (!running && !doc_.selection().empty()) {
      menuCommand("Properties", "Properties");
      menuCommand("Copy", "Copy");
      menuCommand("Move", "Move");
      menuCommand("Delete", "Delete");
    }
    if (!running && !doc_.selection().empty() && doc_.selection().size() <= 2000 && ImGui::MenuItem("Ask AI about this")) {
      const std::string words = ai::steelWords(doc_, {doc_.selection().begin(), doc_.selection().end()});
      askAssistant(words.empty() ? "About what is picked: " : "About the " + words + ": ");
    }
    ImGui::Separator();
  }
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
  if (ImGui::BeginMenu("Scenes")) {
    scenesMenu();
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

static const char* panelIcon(const std::string& n) {
  if (n == "Layers") return "Layer";
  if (n == "Scenes") return "Scenes";
  if (n == "Sculpt") return "Sculpt";
  if (n == "Brushes") return "SculptBrush Standard";
  if (n == "Sheets") return "Sheet";
  if (n == "Components") return "SteelConnect 144";
  if (n == "Drawings") return "SteelDrawings";
  return n == "Properties" ? "Properties" : n == "Materials" ? "Materials" : n == "Display" ? "Display" : n == "Python" ? "Python" : n == "Schedule" ? "Schedule" : "AI";
}

std::vector<App::PanelStack> App::usualStacks() { return {{{"Layers", "Materials", "Scenes", "Display"}, 0}, {{"Properties", "Sheets", "Python", "AI"}, 0}}; }

// ---- panels on the right ----------------------------------------------------------------------------

const std::vector<std::string>& App::panelNames() const {
  static const std::vector<std::string> model = {"Properties", "Layers", "Materials", "Scenes", "Display", "Sheets", "Python", "AI", "Sculpt", "Brushes"};
  static const std::vector<std::string> bim = [] { auto v = model; v.push_back("Schedule"); return v; }();
  static const std::vector<std::string> structural = [] { auto v = model; v.push_back("Components"), v.push_back("Drawings"); return v; }();
  return persona_ == Persona::Bim ? bim : persona_ == Persona::Structural ? structural : model;
}
bool App::panelShown(const std::string& name) const {
  return rightBar_ && std::any_of(stacks_.begin(), stacks_.end(), [&](auto& s) { return s.open < int(s.panels.size()) && s.panels[std::size_t(s.open)] == name; });
}

// To the front in its own place; one that was closed comes back in the lower one.
void App::showPanel(const std::string& name) {
  rightBar_ = true;
  for (auto& s : stacks_)
    for (std::size_t i = 0; i < s.panels.size(); ++i)
      if (s.panels[i] == name) return void(s.open = int(i));
  stacks_.back().panels.push_back(name);
  stacks_.back().open = int(stacks_.back().panels.size()) - 1;
  savePrefs();
}

void App::panelBody(const std::string& n) {
  if (n == "Properties") propertiesPanel();
  else if (n == "Layers") layersPanel();
  else if (n == "Materials") materialsUi_->draw();
  else if (n == "Display") displayPanel();
  else if (n == "Scenes") scenesPanel();
  else if (n == "Sheets") sheetsPanel();
  else if (n == "Sculpt") sculptPanel();
  else if (n == "Brushes") brushesPanel();
  else if (n == "Python") pythonPanel();
  else if (n == "AI") ai_->tab();
  else if (n == "Schedule") schedulePanel();
  else if (n == "Components") steelComponentsPanel();
  else if (n == "Drawings") steelDrawingsPanel();
}

// Two panels one above the other, each with its tabs as icons down the right edge.
void App::sidePanel(const ImVec2& pos, const ImVec2& size) {
  const float u = uiPx();
  std::string sideAsked;
  if (showSideTab_ >= 0) {
    static const char* byNumber[] = {"Properties", "Layers", "Display", "Scenes", "Sheets", "Python", "AI", "Schedule"};
    sideAsked = showSideTab_ == kMaterialsTab ? "Materials" : byNumber[std::clamp(showSideTab_, 0, 7)];
    showPanel(sideAsked);
    showSideTab_ = -1;
  }
  if (persona_ == Persona::Bim && std::none_of(stacks_.begin(), stacks_.end(), [](auto& s) { return std::count(s.panels.begin(), s.panels.end(), "Schedule"); })) stacks_[0].panels.push_back("Schedule");
  if (persona_ == Persona::Structural)
    for (const char* n : {"Components", "Drawings"})
      if (std::none_of(stacks_.begin(), stacks_.end(), [n](auto& s) { return std::count(s.panels.begin(), s.panels.end(), n); })) stacks_[stacks_.size() > 1 ? 1 : 0].panels.push_back(n);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  beginPinned("##side", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Drag the left border to change the width.
  ImGui::SetCursorScreenPos(pos);
  ImGui::InvisibleButton("##width", {5 * u, size.y});
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (ImGui::IsItemActive()) rightWidth_ = std::clamp(rightWidth_ - double(ImGui::GetIO().MouseDelta.x / u), 180.0, 900.0);
  if (ImGui::IsItemDeactivated()) savePrefs();

  // Sculpting on the new screen, the sculpt tools have the whole side; the panels come back afterwards.
  if (sculptColumnWidth() > 0) {
    if (sideAsked == "AI") sculptSideAi_ = true;
    const float head = ImGui::GetFrameHeight() + 2 * u;
    dl->AddRectFilled({pos.x + 5 * u, pos.y}, {pos.x + size.x, pos.y + head}, themed(ImGuiCol_TitleBg));
    // Two tabs: the sculpt tools, and the AI, which can be asked while the sculpt goes on.
    float tx = pos.x + 8 * u;
    for (const bool ai : {false, true}) {
      const char* name = ai ? "AI" : "Sculpt";
      const ImVec2 ts = ImGui::CalcTextSize(name), p{tx, pos.y + u}, box{ts.x + 18 * u, head - u};
      ImGui::SetCursorScreenPos(p);
      if (ImGui::InvisibleButton(ai ? "##sculpt ai" : "##sculpt tools", box)) sculptSideAi_ = ai;
      const bool on = sculptSideAi_ == ai, hot = ImGui::IsItemHovered();
      if (on || hot) dl->AddRectFilled(p, {p.x + box.x, p.y + box.y}, themed(on ? ImGuiCol_TabSelected : ImGuiCol_TabHovered), 4 * u, ImDrawFlags_RoundCornersTop);
      if (on) dl->AddLine({p.x, p.y + box.y - u}, {p.x + box.x, p.y + box.y - u}, IM_COL32(217, 115, 26, 255), 2 * u);
      dl->AddText({p.x + 9 * u, p.y + (box.y - ts.y) / 2}, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled), name);
      tx += box.x + 2 * u;
    }
    ImGui::SetCursorScreenPos({pos.x + 8 * u, pos.y + head + 4 * u});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::BeginChild("sculpt side", {size.x - 12 * u, size.y - head - 8 * u});
    ImGui::PopStyleColor();
    panelBody(sculptSideAi_ ? "AI" : "Sculpt");
    ImGui::EndChild();
    ImGui::End();
    return;
  }

  auto known = [&](const std::string& n) { const auto& all = panelNames(); return std::find(all.begin(), all.end(), n) != all.end(); };
  const int shown = int(std::count_if(stacks_.begin(), stacks_.end(), [&](auto& s) { return std::any_of(s.panels.begin(), s.panels.end(), known); }));
  const float strip = 34 * u, head = ImGui::GetFrameHeight() + 2 * u;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  float y = pos.y;
  struct Change { int from = -1, to = -1; std::string panel; int at = -1; } change;
  bool changed = false, drawn = false;
  for (int k = 0; k < int(stacks_.size()); ++k) {
    auto& s = stacks_[std::size_t(k)];
    if (std::none_of(s.panels.begin(), s.panels.end(), known)) continue;
    s.open = std::clamp(s.open, 0, int(s.panels.size()) - 1);
    if (!known(s.panels[std::size_t(s.open)])) s.open = int(std::find_if(s.panels.begin(), s.panels.end(), known) - s.panels.begin());
    const bool last = drawn || shown < 2;
    const float h = last ? pos.y + size.y - y : std::floor(size.y * float(std::clamp(panelSplit_, 0.15, 0.85)));
    const std::string open = s.panels[std::size_t(s.open)];
    ImGui::PushID(k);
    // The name, and a gear with what can be done with it.
    dl->AddRectFilled({pos.x + 5 * u, y}, {pos.x + size.x, y + head}, themed(ImGuiCol_TitleBg));
    dl->AddText({pos.x + 12 * u, y + (head - ImGui::GetFontSize()) / 2}, themed(ImGuiCol_Text), open.c_str());
    const float g = head - 6 * u;
    const ImVec2 gp{pos.x + size.x - g - 6 * u, y + 3 * u};
    ImGui::SetCursorScreenPos(gp);
    if (ImGui::InvisibleButton("##gear", {g, g})) ImGui::OpenPopup("panelmenu");
    if (ImGui::IsItemHovered()) dl->AddRectFilled(gp, {gp.x + g, gp.y + g}, themed(ImGuiCol_ButtonHovered), 3 * u);
    drawIcon3d(dl, "Options", {gp.x + g * 0.1f, gp.y + g * 0.1f}, g * 0.8f, themed(ImGuiCol_Text), iconAccent());
    // Its tabs down the right edge.
    float iy = y + head + 3 * u;
    const float ix = pos.x + size.x - strip + 2 * u, b = strip - 4 * u;
    std::string menuOf;
    for (int i = 0; i < int(s.panels.size()); ++i) {
      const std::string n = s.panels[std::size_t(i)];
      if (!known(n) || iy + b > y + h) continue;
      const ImVec2 p{ix, iy};
      ImGui::SetCursorScreenPos(p);
      ImGui::PushID(n.c_str());
      if (ImGui::InvisibleButton("tab", {b, b}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight)) {
        s.open = i, changed = true;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) menuOf = n;
      }
      const bool hot = ImGui::IsItemHovered();
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6 * u)) {
        // Along the strip, or over to the other panel.
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        auto* fg = ImGui::GetForegroundDrawList();
        drawIcon3d(fg, panelIcon(n), {mouse.x + 6 * u, mouse.y + 6 * u}, b * 0.7f, themed(ImGuiCol_Text), iconAccent());
        panelDrag_ = n;
      }
      if (i == s.open) dl->AddRectFilled(p, {p.x + b, p.y + b}, themed(ImGuiCol_TabSelected), 4 * u), dl->AddLine({p.x, p.y + 3 * u}, {p.x, p.y + b - 3 * u}, IM_COL32(217, 115, 26, 255), 2 * u);
      else if (hot) dl->AddRectFilled(p, {p.x + b, p.y + b}, themed(ImGuiCol_ButtonHovered), 4 * u);
      drawIcon3d(dl, panelIcon(n), {p.x + b * 0.16f, p.y + b * 0.16f}, b * 0.68f, themed(ImGuiCol_Text), iconAccent());
      if (hot && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", n.c_str());
      ImGui::PopID();
      iy += b + 2 * u;
    }
    if (iy + b <= y + h) {
      ImGui::SetCursorScreenPos({ix, iy});
      ImGui::PushStyleColor(ImGuiCol_Button, 0);
      if (ImGui::Button("+", {b, b * 0.8f})) ImGui::OpenPopup("add panel");
      ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("More panels");
    }
    if (ImGui::BeginPopup("add panel")) {
      for (auto& n : panelNames()) {
        int where = -1;
        for (int q = 0; q < int(stacks_.size()); ++q) if (std::count(stacks_[std::size_t(q)].panels.begin(), stacks_[std::size_t(q)].panels.end(), n)) where = q;
        if (ImGui::MenuItem(n.c_str(), nullptr, where == k)) change = {where, where == k ? -2 : k, n, -1};
      }
      ImGui::EndPopup();
    }
    if (!menuOf.empty()) ImGui::OpenPopup("panelmenu");
    if (ImGui::BeginPopup("panelmenu")) {
      ImGui::TextDisabled("%s", open.c_str());
      if (ImGui::MenuItem(k == 0 ? "Move to the lower panel" : "Move to the upper panel")) change = {k, 1 - k, open, -1};
      if (ImGui::MenuItem("Close")) change = {k, -2, open, -1};
      ImGui::Separator();
      if (ImGui::MenuItem("Hide the panels")) rightBar_ = false, changed = true;
      if (ImGui::MenuItem("Put the panels back as they were")) stacks_ = usualStacks(), panelSplit_ = 0.45, changed = true, change = {};
      ImGui::EndPopup();
      if (stacks_.size() < 2 || k >= int(stacks_.size())) { ImGui::PopID(); break; }
    }
    // What is in it.
    ImGui::SetCursorScreenPos({pos.x + 8 * u, y + head + 4 * u});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::BeginChild("body", {size.x - strip - 12 * u, h - head - 8 * u});
    ImGui::PopStyleColor();
    panelBody(open);
    ImGui::EndChild();
    y += h;
    if (!last) {
      dl->AddLine({pos.x + 5 * u, y - u}, {pos.x + size.x, y - u}, themed(ImGuiCol_Border), u);
      ImGui::SetCursorScreenPos({pos.x + 5 * u, y - 4 * u});
      ImGui::InvisibleButton("##split", {size.x - 5 * u, 6 * u});
      if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive()) panelSplit_ = std::clamp(double((mouse.y - pos.y) / size.y), 0.15, 0.85);
      if (ImGui::IsItemDeactivated()) changed = true;
    }
    if (!panelDrag_.empty() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && mouse.x > pos.x && mouse.y >= y - h && mouse.y < y) {
      int from = -1;
      for (int q = 0; q < int(stacks_.size()); ++q) if (std::count(stacks_[std::size_t(q)].panels.begin(), stacks_[std::size_t(q)].panels.end(), panelDrag_)) from = q;
      change = {from, k, panelDrag_, std::max(0, int((mouse.y - (y - h) - head) / (b + 2 * u)))};
    }
    drawn = true;
    ImGui::PopID();
  }
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) panelDrag_.clear();
  if (!change.panel.empty()) {
    if (change.from >= 0) std::erase(stacks_[std::size_t(change.from)].panels, change.panel);
    if (change.to >= 0) {
      auto& s = stacks_[std::size_t(change.to)];
      const int at = change.at < 0 ? int(s.panels.size()) : std::min(change.at, int(s.panels.size()));
      s.panels.insert(s.panels.begin() + at, change.panel);
      s.open = at;
    }
    changed = true;
  }
  if (std::all_of(stacks_.begin(), stacks_.end(), [&](auto& s) { return std::none_of(s.panels.begin(), s.panels.end(), known); })) stacks_ = usualStacks(), rightBar_ = false;
  if (changed) savePrefs();
  ImGui::End();
}

// The edges of a display mode, and how smooth Rendered is. All of it is under Options > Display modes as well.
void App::edgeControls(ModeStyle& style) {
  const float u = uiPx();
  const int mode = int(&style - prefs_.mode);
  bool changed = false;
  auto colour = [&](const char* id, Rgb& c) {
    float f[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
    if (ImGui::ColorEdit3(id, f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) c = {int(f[0] * 255 + 0.5f), int(f[1] * 255 + 0.5f), int(f[2] * 255 + 0.5f)}, changed = true;
  };
  auto width = [&](const char* id, double& w) {
    float f = float(w);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::SliderFloat(id, &f, 0.5f, 6, "%.1f px")) w = std::round(f * 2) / 2;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
  };
  const float second = 100 * u, half = 130 * u;
  ImGui::SeparatorText("Edges");
  ImGui::BeginDisabled(!views_[activeView_].opt.edges || !style.edges);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Colour");
  ImGui::SameLine(second);
  if (style.edgeColour == 0) colour("##edge colour", style.edgeSingle), ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  changed |= ImGui::Combo("##edge colours", &style.edgeColour, "One colour\0The object's\0");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Width");
  ImGui::SameLine(second);
  width("##edge width", style.edgeWidth);
  changed |= ImGui::Checkbox("Smooth edges", &style.smoothEdges);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Where two faces run on into each other");
  ImGui::SameLine(half);
  changed |= ImGui::Checkbox("Seams", &style.seams);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Where a closed face, such as a cylinder's, meets itself");
  changed |= ImGui::Checkbox("Isocurves", &style.isocurves);
  ImGui::SameLine(half);
  changed |= ImGui::Checkbox("Mesh wires", &style.meshWires);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Naked edges");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Edges of one face only: the rim of a surface, or a gap in what should be closed.\nEdges with more than two faces show in orange.");
  ImGui::SameLine(second);
  if (style.naked == 1) colour("##naked colour", style.nakedColour), ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  changed |= ImGui::Combo("##naked", &style.naked, "As the others\0Own colour\0Hidden\0");
  if (style.naked == 1) ImGui::Dummy({second - ImGui::GetStyle().ItemSpacing.x, 1}), ImGui::SameLine(second), width("##naked width", style.nakedWidth);
  ImGui::EndDisabled();
  if (mode != 0) {
    changed |= ImGui::Checkbox("Outline", &style.outline);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("A line where a round form turns away from the eye, which has no edge of its own");
    if (style.outline) ImGui::SameLine(second), colour("##outline colour", style.outlineColour), ImGui::SameLine(), width("##outline width", style.outlineWidth);
  }
  if (mode == 2) {
    ImGui::SeparatorText("Smoothness");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    changed |= ImGui::Combo("##smoothness", &style.smoothness, "As in Shaded\0Smooth\0Very smooth\0");
    changed |= ImGui::Checkbox("Even out a still view", &style.still);
  }
  if (changed) savePrefs();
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
  // Kept with the settings: what this view's display mode looks like.
  ModeStyle& style = prefs_.mode[displayModeOf(o)];
  edgeControls(style);
  Rgb& back = style.background == 1 ? style.solid : prefs_.colBack;
  float colour[3] = {back.r / 255.f, back.g / 255.f, back.b / 255.f};
  if (style.background < 2 && ImGui::ColorEdit3("Background", colour, ImGuiColorEditFlags_NoInputs))
    back = {int(colour[0] * 255 + 0.5f), int(colour[1] * 255 + 0.5f), int(colour[2] * 255 + 0.5f)}, savePrefs();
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

// In the menu of a view's title.
void App::scenesMenu() {
  menuCommand("New scene", "Scene Save");
  const auto all = scenes::names(doc_);
  if (!all.empty()) {
    menuCommand("Next", "Scene Next");
    menuCommand("Previous", "Scene Previous");
    menuCommand("Play", "Scene Play");
    ImGui::Separator();
    for (auto& n : all) {
      ImGui::PushID(n.c_str());
      if (ImGui::MenuItem(n.c_str())) sceneGo(n);
      ImGui::PopID();
    }
  }
  ImGui::Separator();
  menuCommand("Show the panel", "Scenes", panelShown("Scenes"));
}

// ---- object snaps and selection filter ---------------------------------------------------------------

void App::snapBar(const ImVec2& pos, const ImVec2& size) {
  const float u = uiPx();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 3 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6 * u, 2 * u});
  beginPinned("##osnaps", nullptr, kPane | ImGuiWindowFlags_NoScrollWithMouse);
  // A button that stays down.
  auto toggle = [&](const char* name, bool* held) {
    const bool on = *held;
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(0.85f, 0.45f, 0.10f, 0.30f) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    const bool hit = ImGui::Button(name);
    ImGui::PopStyleColor(2);
    if (hit) *held = !on;
    return hit;
  };
  auto head = [&](const char* name, bool on) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? themed(ImGuiCol_TabSelected) : 0);
    ImGui::PushStyleColor(ImGuiCol_Text, themed(on ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    bool hit = ImGui::Button(name);
    ImGui::PopStyleColor(2);
    ImGui::SameLine();
    return hit;
  };
  bool changed = false;
  auto filterBar = [&] {
    if (persona_ == Persona::Structural) return steelSwitchRow();   // Tekla's selection switches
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
      changed |= toggle(f.name, &(selFilter_.*(f.flag)));
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        // Right click: only this kind; again: everything.
        bool alone = selFilter_.*(f.flag);
        for (auto& g : fs)
          if (g.flag != f.flag) alone = alone && !(selFilter_.*(g.flag));
        for (auto& g : fs) selFilter_.*(g.flag) = alone || g.flag == f.flag;
        // The kinds that have no button here (they are in the Filter button's own list) go along.
        selFilter_.hatches = selFilter_.blocks = selFilter_.subds = selFilter_.clouds = selFilter_.lights = alone;
        changed = true;
      }
      ImGui::SameLine(0, 4 * u);
    }
    ImGui::EndDisabled();
    bool off = !selFilter_.on;
    if (toggle("Disable", &off)) selFilter_.on = !off, changed = true;
    if (changed) applyFilterChange();
  };
  auto snapRow = [&] {
    // Ctrl held while a point is wanted: the one-time snaps take the strip, as in Rhino.
    if (ImGui::GetIO().KeyCtrl && commandWantsPoint()) {
      for (const char* n : {"NoSnap", "From", "Between", "Along", "AlongParallel", "PerpFrom", "TanFrom", "OnCrv", "OnSrf", "OnPolysrf", "OnMesh", "Percent"}) {
        if (ImGui::SmallButton(n) && session_.startPointMod(n)) print(session_.prompt());
        ImGui::SameLine(0, 4 * u);
      }
      return;
    }
    ImGui::BeginDisabled(!snaps_.osnap);
    for (auto& n : snapNames()) {
      bool on = snaps_.*(n.flag), once = oneShot_ == n.flag;
      if (once) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(214, 96, 10, 255));
      if (toggle(n.label, &on)) {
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
      ImGui::SameLine(0, 4 * u);
    }
    ImGui::TextDisabled("|");
    ImGui::SameLine(0, 4 * u);
    changed |= toggle("Project", &snaps_.project);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Snapped points go down onto the construction plane");
    ImGui::SameLine(0, 4 * u);
    ImGui::EndDisabled();
    bool off = !snaps_.osnap;
    if (toggle("Disable", &off)) snaps_.osnap = !off, changed = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Hold Alt to turn snaps the other way for a moment");
    if (changed) savePrefs();
  };
  // Both side by side where there is room, the filter at the right; else one at a time.
  const bool both = snapsWide_ + filterWide_ + 40 * u < size.x;
  if (!both) {
    if (head("Osnap", !snapBarFilter_)) snapBarFilter_ = false;
    if (head("Filter", snapBarFilter_)) snapBarFilter_ = true;
  }
  if (both || !snapBarFilter_) {
    const float x = ImGui::GetCursorScreenPos().x;
    snapRow();
    ImGui::SameLine(0, 0);
    snapsWide_ = ImGui::GetCursorScreenPos().x - x;
  }
  if (both || snapBarFilter_) {
    if (both) ImGui::SetCursorScreenPos({pos.x + size.x - filterWide_ - 8 * u, pos.y + 3 * u});
    const float x = ImGui::GetCursorScreenPos().x;
    if (both) ImGui::GetWindowDrawList()->AddLine({x - 6 * u, pos.y + 5 * u}, {x - 6 * u, pos.y + size.y - 5 * u}, themed(ImGuiCol_Border), u);
    changed = false;
    filterBar();
    ImGui::SameLine(0, 0);
    filterWide_ = ImGui::GetCursorScreenPos().x - x;
  }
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
  beginPinned("##status", nullptr, kPane | ImGuiWindowFlags_NoScrollWithMouse);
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
  if (hoverValid_ && base && pointWanted()) std::snprintf(b, sizeof b, "%.3f %s", (hoverSnap_.point - *base).length(), unitName(doc_.state().units));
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
  if (pane("SmartTrack", smartTrack_, "Rest on a snap for a moment: lines through that point then hold the cursor")) runShortcut("SmartTrack");
  ImGui::SameLine();
  if (pane("Gumball", gumballOn_, "Handles for moving, turning and scaling the selection. Right click: alignment")) gumballOn_ = !gumballOn_;
  if (ImGui::BeginPopupContextItem("gb")) {
    if (ImGui::MenuItem("Align to CPlane", nullptr, gumballAlign_ == GumballAlign::CPlane)) gumballAlign_ = GumballAlign::CPlane, savePrefs();
    if (ImGui::MenuItem("Align to object", nullptr, gumballAlign_ == GumballAlign::Object)) gumballAlign_ = GumballAlign::Object, savePrefs();
    if (ImGui::MenuItem("Align to World", nullptr, gumballAlign_ == GumballAlign::World)) gumballAlign_ = GumballAlign::World, savePrefs();
    if (ImGui::MenuItem("Align to view", nullptr, gumballAlign_ == GumballAlign::View)) gumballAlign_ = GumballAlign::View, savePrefs();
    ImGui::Separator();
    if (ImGui::MenuItem("Reset gumball", nullptr, false, !gumball_.placedFor.empty())) gumball_.placedFor.clear();
    if (ImGui::MenuItem("Gumball settings...")) optionsAt("Gumball");
    ImGui::TextDisabled("Double-click and drag a handle to move the gumball itself.");
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (pane("Auto CPlane", autoCPlane_, "The construction plane follows what is picked, and goes back after")) runShortcut("AutoAlignCPlane"), changed = false;
  ImGui::SameLine();
  if (pane("Record History", history::recording(), "Lofts and other results follow their curves when they change"))
    toggleHistory();
  ImGui::SameLine();
  if (pane("Filter", selFilter_.on, "Selection filter. Right click: which kinds can be picked")) {
    if (snapBar_) selFilter_.on = !selFilter_.on, applyFilterChange();
    else snapBar_ = snapBarFilter_ = true;
  }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("selfilter");
  selectionFilterPopup();
  ImGui::SameLine(0, 10 * u);
  // Information, one piece at a time.
  std::string info;
  switch (infoPane_ % 4) {
    case 0:
      if (persona_ == Persona::Structural) {   // as Tekla's status bar counts
        const std::size_t objects = doc_.selection().size(), handles = steelHandleCount();
        info = std::to_string(objects) + (objects == 1 ? " object and " : " objects and ") + std::to_string(handles) +
               (handles == 1 ? " handle selected" : " handles selected");
        break;
      }
      info = doc_.selection().empty() ? doc_.summary()
                                      : std::to_string(doc_.selection().size()) + " object" + (doc_.selection().size() == 1 ? "" : "s") + " selected";
      break;
    case 1: {
      char t[64];
      std::snprintf(t, sizeof t, "Tolerance %g %s", doc_.state().absoluteTolerance, unitName(doc_.state().units));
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
  beginPinned("##command", nullptr,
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
      cmdRows_ = std::clamp(int(std::lround(rows)), 0, 20);
      scrollLog_ = true;
    }
    if (ImGui::IsItemDeactivated()) savePrefs();
    ImGui::SetCursorPos(keep);
  }
  const auto wrong = [](const std::string& l) {
    return l.find("failed") != std::string::npos || l.find("Unknown") != std::string::npos || l.find(": the ") != std::string::npos || l.find("error") != std::string::npos;
  };
  const bool oneLine = historyRows() < 1;                 // the last message stands in the box itself
  if (!oneLine) {
  ImGui::BeginChild("log", {0, -inputH}, ImGuiChildFlags_None);
  for (auto& l : log_) {
    const bool err = wrong(l);
    if (err) ImGui::PushStyleColor(ImGuiCol_Text, lightTheme_ ? ImVec4(0.75f, 0.15f, 0.10f, 1) : ImVec4(0.95f, 0.55f, 0.45f, 1));
    ImGui::TextUnformatted(l.c_str());
    if (err) ImGui::PopStyleColor();
  }
  if (scrollLog_) {
    ImGui::SetScrollHereY(1.0f);
    scrollLog_ = false;
  }
  ImGui::EndChild();
  }

  std::string prompt = asking_ ? asking_->ask + (asking_->def.empty() ? "" : " <" + asking_->def + ">")
                       : session_.status() == CommandSession::Status::Collecting ? promptText()
                       : !wantPoints_.empty()                                     ? "Select objects. Enter when done"
                       : pushPulling()                                           ? ppPrompt()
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
  if (focusInput_ && wordsFirst_ > 0) focusInput_ = false;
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
  const std::string said = !oneLine || log_.empty() ? "" : log_.back().rfind("Command: ", 0) == 0 ? log_.back().substr(9) : log_.back();
  const bool bad = !said.empty() && wrong(said);
  if (bad) ImGui::PushStyleColor(ImGuiCol_TextDisabled, lightTheme_ ? ImVec4(0.75f, 0.15f, 0.10f, 1) : ImVec4(0.95f, 0.55f, 0.45f, 1));
  bool enter = ImGui::InputTextWithHint("##cmd", said.c_str(), &input_,
                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                                    ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackCharFilter |
                                    ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_EscapeClearsAll |  // not back to what it held first
                                    // Ctrl+Z is the model's undo: the box's own would put old commands back on the line.
                                    ImGuiInputTextFlags_NoUndoRedo | (shortcutTaken_ ? ImGuiInputTextFlags_ReadOnly : 0),
                                cb, this);
  if (bad) ImGui::PopStyleColor();
  io.ConfigInputTextEnterKeepActive = keep;
  bool inputActive = ImGui::IsItemActive();
  cmdActive_ = inputActive;
  if (ImGui::IsItemClicked() && persona_ == Persona::Structural) steelCommandClicked();
  enter = enter || spaceEnter_;
  // A second Enter close on the first: the box has just come back and its own key routing is a picture behind.
  if (!enter && inputActive && enterAt_ != ImGui::GetFrameCount() && !io.KeyCtrl &&
      (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
    enter = true;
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
      const auto shortFor = c || w ? std::nullopt : aliasFor(name);
      if (c || w || shortFor) dl->AddText({o.x + 230 * u, o.y + 2 * u}, ImGui::GetColorU32(ImGuiCol_TextDisabled), (c ? c->help : w ? w->help : "Short for " + shortFor->second).c_str());
    }
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  if (pick.empty()) return;
  input_.clear();
  suggestions_.clear();
  suggestAt_ = -1;
  focusInput_ = true;
  if (auto k = aliasFor(pick)) runMacro(k->second);
  else startCommand(pick);
}

}  // namespace ak::app
