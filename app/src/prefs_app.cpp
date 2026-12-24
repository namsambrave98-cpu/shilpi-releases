// Where the settings of prefs.hpp act: how the views look, what follows the cursor, what happens
// after a command and when a file opens.
#include "app.hpp"
#include "layers_panel.hpp"
#include "settings.hpp"

#include <akriti/clipping.hpp>
#include <akriti/materials.hpp>
#include <akriti/surfaces.hpp>

#include <GLFW/glfw3.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace ak::app {

namespace {
constexpr double kPiP = 3.14159265358979323846;

std::array<float, 4> background(const Rgb& c) { return {c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f}; }
}  // namespace

// ---- how a view is drawn ----------------------------------------------------------------------

int App::displayModeOf(const render::DisplayOptions& o) const { return o.rendered ? 2 : !o.shaded ? 0 : o.xray ? 3 : 1; }

render::DisplayOptions App::styled(const ViewPanel& v) const {
  render::DisplayOptions o = v.opt;
  const int m = displayModeOf(o);
  const ModeStyle& s = prefs_.mode[m];
  o.gridMajor = asColor(prefs_.colGridMajor), o.gridMinor = asColor(prefs_.colGridMinor);
  o.axisX = asColor(prefs_.colAxisX), o.axisY = asColor(prefs_.colAxisY);
  o.lockedColor = asColor(prefs_.colLocked);
  o.selection = asColor(prefs_.colSelected);
  // The view's own boxes (Display panel) and the mode's both have to allow a thing.
  // Technical and Pen have a look of their own, and a layout's page shows what will print.
  if (o.hiddenLine || !modelView(int(&v - views_.data()))) return o;
  o.grid = o.grid && s.grid;
  o.axes = o.axes && s.gridAxes;
  o.edges = o.edges && s.edges;
  o.curves = s.curves, o.points = s.points, o.lights = s.lights, o.clippingPlanes = s.clipping, o.isocurves = s.isocurves;
  o.edgeWidth = float(s.edgeWidth), o.curveWidth = float(s.curveWidth), o.pointSize = float(s.pointSize);
  o.edgeColor = asColor(s.edgeSingle);
  o.wireOneColor = m == 0 && s.edgeColour == 0;
  o.edgesOwnColor = m != 0 && s.edgeColour == 1;
  if ((m == 1 || m == 3) && s.faces == 1) o.faceColor = asColor(s.faceSingle);
  if (m == 3) o.ghostOpacity = float(s.ghost / 100);
  return o;
}

// The colour behind the model, which the view's title and cursor also go by.
void App::styleBackground(ViewPanel& v) {
  const ModeStyle& s = styleOf(v);
  v.opt.background = background(s.background == 0 ? prefs_.colBack : s.background == 1 ? s.solid : s.top);
  v.opt.selection = asColor(prefs_.colSelected);
}

// Two or four colours behind the model, where the mode asks for them.
void App::drawBackground(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size) const {
  const ModeStyle& s = styleOf(v);
  const bool four = s.background == 3;
  dl->AddRectFilledMultiColor(p0, {p0.x + size.x, p0.y + size.y}, ink(s.top), ink(four ? s.topRight : s.top),
                              ink(four ? s.bottomRight : s.bottom), ink(s.bottom));
}

// Turning a view, about the gumball when that is asked for.
void App::orbitView(ViewPanel& v, double dx, double dy) {
  if (!prefs_.gbRotateView || !gumballOn_ || doc_.selection().empty() || !gumball_.box.valid()) return v.cam.orbit(dx, dy);
  const Vec3 pivot = gumball_.centre;
  v.cam.orbit(0, 0);  // a flat view becomes a perspective one first
  const Vec3 rel = v.cam.target - pivot;
  const double a = rel.dot(v.cam.right()), b = rel.dot(v.cam.up()), c = rel.dot(v.cam.forward());
  v.cam.orbit(dx, dy);
  v.cam.target = pivot + v.cam.right() * a + v.cam.up() * b + v.cam.forward() * c;
}

// ---- beside the cursor ------------------------------------------------------------------------

void App::drawTips(const ViewPanel& v, ImDrawList* dl, ImVec2 mouse) {
  std::vector<std::string> lines;
  char b[160];
  if (pointWanted() && hoverValid_) {
    const Vec3 at = hoverSnap_.point;
    const auto base = trackBase();
    const Plane cp = v.cam.cplane();
    if (prefs_.tipDistance && base) std::snprintf(b, sizeof b, "%.6g", (at - *base).length()), lines.push_back(b);
    if (prefs_.tipRelative && base) {
      const Vec3 d = at - *base;
      const double x = d.dot(cp.xAxis), y = d.dot(cp.yAxis);
      std::snprintf(b, sizeof b, "@%.6g, %.6g  <%.4g", x, y, std::atan2(y, x) * 180 / kPiP);
      lines.push_back(b);
    }
    if (prefs_.tipPoint) {
      const Vec3 d = at - cp.origin;
      std::snprintf(b, sizeof b, "%.6g, %.6g, %.6g", d.dot(cp.xAxis), d.dot(cp.yAxis), d.dot(cp.normal()));
      lines.push_back(b);
    }
  }
  if (prefs_.tipPrompt && session_.status() == CommandSession::Status::Collecting) lines.push_back(session_.prompt());
  if (prefs_.tipGumball && gumball_.hover > Gumball::None && gumball_.active < 0) {
    const int h = gumball_.hover;
    lines.insert(lines.begin(), h == Gumball::Free ? "Move freely; Ctrl-drag moves the gumball"
                                : h <= Gumball::MoveZ ? "Move; Ctrl-drag extrudes"
                                : h <= Gumball::RotZ  ? "Rotate"
                                : h <= Gumball::ScaleZ ? "Scale; Shift for all three"
                                : h <= Gumball::PlaneZ ? "Move in this plane"
                                                       : "Extrude");
  }
  if (prefs_.tipQuiet && lines.size() > 1) lines.resize(1);
  const float u = uiPx();
  ImVec2 p{mouse.x + float(prefs_.tipX) * u + 6 * u, mouse.y + float(prefs_.tipY) * u + 16 * u};
  for (auto& line : lines) {
    const ImVec2 ts = ImGui::CalcTextSize(line.c_str());
    dl->AddRectFilled({p.x - 3 * u, p.y - 2 * u}, {p.x + ts.x + 3 * u, p.y + ts.y + 2 * u}, IM_COL32(255, 255, 255, 215), 2.0f);
    dl->AddText(p, IM_COL32(20, 20, 20, 255), line.c_str());
    p.y += ts.y + 5 * u;
  }
}

// The menu of the gumball's ball.
void App::gumballMenu(int index) {
  if (gumball_.view != index || !ImGui::BeginPopup("##gumballmenu")) return;
  auto back = [this] { gumball_.placedFor.clear(), gumball_.turnedFor.clear(); };
  if (ImGui::MenuItem("Align with the construction plane", nullptr, gumballAlign_ == GumballAlign::CPlane)) gumballAlign_ = GumballAlign::CPlane, back(), savePrefs();
  if (ImGui::MenuItem("Align with the world", nullptr, gumballAlign_ == GumballAlign::World)) gumballAlign_ = GumballAlign::World, back(), savePrefs();
  if (ImGui::MenuItem("Put it back in the middle")) back();
  ImGui::Separator();
  if (ImGui::MenuItem("Gumball options...")) optionsAt("Gumball");
  if (ImGui::MenuItem("Turn the gumball off")) gumballOn_ = false, savePrefs();
  ImGui::EndPopup();
}

// ---- nudging control points along the surface -------------------------------------------------

void App::moveControlPointsAlong(double right, double up, double out, double step) {
  const Plane cp = views_[std::size_t(activeView_)].cam.cplane();
  const bool polygon = prefs_.nudgeAlong == 4;
  std::map<std::pair<ObjectId, int>, Vec3> moves;
  for (auto& [id, i] : cpSel_) {
    const auto o = doc_.get(id);
    const auto* net = o ? controlNet(id) : nullptr;
    if (!net || net->edit || o->subd || o->cage) {  // no control net of its own: along the construction plane
      moveControlPointsBy((cp.xAxis * right + cp.yAxis * up + cp.normal() * out) * step, false);
      return;
    }
    const int n = int(net->points.size());
    const Vec3 p = net->points[std::size_t(i)];
    // The direction along the net from this point: towards the next one, or the one before when going back.
    auto along = [&](int stride, int line, bool closed, double way) {
      const int at = line > 1 ? (i / stride) % line : 0;
      auto other = [&](int k) -> std::optional<Vec3> {
        int to = at + k;
        if (closed) to = (to + line) % line;
        if (to < 0 || to >= line) return std::nullopt;
        const int j = i + (to - at) * stride;
        return j >= 0 && j < n ? std::optional<Vec3>(net->points[std::size_t(j)]) : std::nullopt;
      };
      const auto next = other(1), prev = other(-1);
      Vec3 d;
      if (polygon) d = way >= 0 ? (next ? *next - p : prev ? p - *prev : Vec3{}) : (prev ? p - *prev : next ? *next - p : Vec3{});
      else d = (next ? *next : p) - (prev ? *prev : p);
      return d.length() > 1e-12 ? d.normalized() : Vec3{};
    };
    const bool surface = net->uCount > 0;
    const Vec3 u = surface ? along(net->vCount, net->uCount, net->closedU, right) : along(1, n, net->closedU, right);
    Vec3 w = surface ? along(1, net->vCount, net->closedV, up) : cp.normal().cross(u);
    if (w.length() < 1e-9) w = cp.yAxis;
    Vec3 normal = u.cross(w);
    normal = normal.length() > 1e-9 ? normal.normalized() : cp.normal();
    moves[{id, i}] = (u * right + w.normalized() * up + normal * out) * step;
  }
  try {
    editPicked("Move control points", [&](const Object& o, const std::vector<int>& picked) {
      TopoDS_Shape r = o.shape;
      for (int i : picked)
        if (auto at = moves.find({o.id, i}); at != moves.end()) r = srf::moveControlPoints(r, {i}, at->second);
      return r;
    });
  } catch (const std::exception& e) {
    print(std::string("Could not move the control points: ") + e.what());
  }
}

// ---- after a command, and every frame ---------------------------------------------------------

void App::alertAfter(double seconds) {
  if (!prefs_.alertOn || seconds < prefs_.alertSeconds) return;
  char b[80];
  std::snprintf(b, sizeof b, "That took %.0f seconds", seconds);
  print(b);
  if (prefs_.alertSound) systemBeep();
  if (prefs_.alertFlash && window_) glfwRequestWindowAttention(window_);
  if (!prefs_.alertMacro.empty() && session_.status() != CommandSession::Status::Collecting) runMacro(prefs_.alertMacro);
}

void App::prefsChanged() {
  std::vector<std::string> folders;
  std::istringstream in(prefs_.textureFolders);
  for (std::string line; std::getline(in, line);) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '/' || line.back() == '\\')) line.pop_back();
    if (!line.empty()) folders.push_back(line);
  }
  setPictureFolders(std::move(folders));
  if (layersUi_) layersUi_->newLayerColor = asColor(prefs_.colNewLayer);
}

void App::prefsFrame() {
  const bool idle = session_.status() != CommandSession::Status::Collecting;
  // Commands for each file that is opened.
  if (startupDue_ && idle) {
    startupDue_ = false;
    if (!prefs_.startupCommands.empty()) runLines(prefs_.startupCommands);
    startupDue_ = false;  // a command there that opens a file does not start them over
  }
  // New surfaces get their isocurves, as part of the step that made them.
  if (idle && !doc_.inTransaction() && doc_.lastCreated() != isoSeen_) {
    isoSeen_ = doc_.lastCreated();
    if (prefs_.isocurvesShow) {
      std::vector<ObjectId> bare;
      for (ObjectId id : isoSeen_)
        if (auto o = doc_.get(id); o && o->isocurves == 0) {
          const GeomKind k = o->kind();
          if (k == GeomKind::Surface || k == GeomKind::PolySurface || k == GeomKind::Solid) bare.push_back(id);
        }
      if (!bare.empty()) {
        doc_.begin("Isocurves");
        for (ObjectId id : bare) {
          Object o = *doc_.get(id);
          o.isocurves = prefs_.isocurveDensity;
          doc_.replace(id, std::move(o));
        }
        doc_.commitQuiet();
      }
    }
  }
  // Points come on for a picked curve, light or clipping plane, and go off again with it.
  std::set<ObjectId> wanted;
  if (prefs_.autoPoints && idle && doc_.selection().size() == 1)
    if (auto o = doc_.get(*doc_.selection().begin()); o && (o->kind() == GeomKind::Curve || o->kind() == GeomKind::Light || clip::isClippingPlane(*o)))
      wanted.insert(o->id);
  for (auto it = autoOn_.begin(); it != autoOn_.end();) {
    const ObjectId id = *it;
    const bool inUse = wanted.count(id) || std::any_of(cpSel_.begin(), cpSel_.end(), [&](auto& p) { return p.first == id; });
    if (inUse) ++it;
    else pointsOn_.erase(id), it = autoOn_.erase(it);
  }
  for (ObjectId id : wanted)
    if (!pointsOn_.count(id)) pointsOn_.insert(id), autoOn_.insert(id);
  // The lens of a view as it turns to perspective; parallel views that move together.
  const bool ownLens = prefs_.lens != Prefs{}.lens;
  for (std::size_t i = 0; i < views_.size(); ++i) {
    ViewPanel& v = views_[i];
    const bool deep = v.cam.perspective();
    if (deep && !wasPerspective_[i] && ownLens && modelView(int(i))) v.cam.fovYDeg = 2 * std::atan(12.0 / prefs_.lens) * 180 / kPiP;
    wasPerspective_[i] = deep;
  }
  if (prefs_.linkedViews) {
    const std::size_t from = std::size_t(activeView_);
    const render::Camera& lead = views_[from].cam;
    const render::Camera& was = linkSeen_[from];
    if (modelView(activeView_) && !lead.perspective() && ((lead.target - was.target).length() > 1e-9 || std::abs(lead.orthoHeight - was.orthoHeight) > 1e-9))
      for (std::size_t i = 0; i < views_.size(); ++i)
        if (i != from && modelView(int(i)) && !views_[i].cam.perspective() && !views_[i].locked) views_[i].cam.target = lead.target, views_[i].cam.orthoHeight = lead.orthoHeight;
  }
  for (std::size_t i = 0; i < views_.size(); ++i) linkSeen_[i] = views_[i].cam;
}

}  // namespace ak::app
