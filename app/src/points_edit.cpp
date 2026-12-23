// Control-point editing, as Rhino's PointsOn: show the control points of curves and surfaces,
// click to pick them (Shift adds, Ctrl removes), drag to move them on the construction plane.
#include "app.hpp"

#include <akriti/annotation.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <TopoDS.hxx>
#include <TopoDS_TShape.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <sstream>
#include <cctype>
#include <cmath>

namespace ak::app {

namespace {
std::string lowerOf(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
}  // namespace

const App::CpCache* App::controlNet(ObjectId id) {
  auto o = doc_.get(id);
  if (!o) return nullptr;
  const void* key = o->shape.TShape().get();
  auto it = cpCache_.find(id);
  if (it != cpCache_.end() && it->second.tshape == key) return &it->second;
  CpCache c;
  c.tshape = key;
  try {
    auto net = srf::controlPoints(o->shape);
    c.points = net.points;
    c.uCount = net.uCount;
    c.vCount = net.vCount;
  } catch (const std::exception&) {
    return nullptr;
  }
  return &(cpCache_[id] = c);
}

// "PointsOn #3 #5" or "CurvatureGraph all": select the named objects, then run the bare command.
static std::string takeObjectArgs(Document& doc, const std::string& lowered) {
  std::stringstream ss(lowered);
  std::string head, tok;
  ss >> head;
  std::vector<ObjectId> ids;
  bool any = false;
  while (ss >> tok) {
    any = true;
    if (tok == "all") {
      for (auto id : doc.objectIds())
        if (auto o = doc.get(id); o && doc.isSelectable(*o)) ids.push_back(id);
    } else if (tok.size() > 1 && tok[0] == '#' && tok.find('.') == std::string::npos) {
      try {
        ids.push_back(ObjectId(std::stoull(tok.substr(1))));
      } catch (const std::exception&) {
      }
    } else if (tok != "enter") {
      return lowered;  // not an object list: leave the line alone
    }
  }
  if (!any) return lowered;
  doc.clearSelection();
  for (auto id : ids)
    if (doc.get(id)) doc.select(id);
  return head;
}

bool App::pointsCommand(const std::string& line) {
  std::string l = takeObjectArgs(doc_, lowerOf(line));
  while (!l.empty() && l.back() == ' ') l.pop_back();
  if (l == "pointson") {
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && srf::hasControlPoints(o->shape)) pointsOn_.insert(id), ++n;
    if (n == 0) print("Select curves or surfaces first, then PointsOn (F10). Polysurfaces need Explode first.");
    else print("Control points on for " + std::to_string(n) + " object" + (n == 1 ? "" : "s") +
               ". Click points to pick them (Shift adds), drag to move. PointsOff (F11) hides them.");
    doc_.clearSelection();
    return true;
  }
  if (l == "pointsoff") {
    pointsOn_.clear();
    cpSel_.clear();
    print("Control points off");
    return true;
  }
  return false;
}

bool App::displayModeCommand(const std::string& line) {
  std::string l = takeObjectArgs(doc_, lowerOf(line));
  while (!l.empty() && l.back() == ' ') l.pop_back();
  // Rhino's surface analysis views, for every view at once.
  auto analysis = [&](int a, const char* msg) {
    for (auto& v : views_) {
      v.opt.analysis = a;
      if (a) v.opt.shaded = true, v.opt.rendered = false;
    }
    print(msg);
    return true;
  };
  if (l == "zebra") return analysis(1, "Zebra stripes on. Smooth joins show unbroken stripes. ZebraOff turns them off.");
  if (l == "zebraoff" || l == "emapoff") return analysis(0, "Surface analysis off");
  if (l == "emap") return analysis(2, "Environment map on. EMapOff turns it off.");
  if (l.rfind("curvatureanalysis", 0) == 0 && l != "curvatureanalysisoff") {
    double radius = 50;
    std::stringstream ss(l.substr(17));
    double r = 0;
    if (ss >> r && r > 0) radius = r;
    for (auto& v : views_) v.opt.curvatureRed = float(1.0 / radius);
    char buf[160];
    std::snprintf(buf, sizeof buf,
                  "Curvature: blue is flat, then green and yellow, red where the radius is %g mm or tighter. "
                  "CurvatureAnalysis <radius> changes the scale.", radius);
    return analysis(4, buf);
  }
  if (l == "curvatureanalysisoff") return analysis(0, "Curvature colours off");
  if (l == "draftangleanalysis")
    return analysis(3, "Draft angle: green draws upwards (more than 3 degrees), blue is near vertical, red is undercut.");
  if (l == "draftangleanalysisoff") return analysis(0, "Draft angle colours off");
  if (l == "showedges") {
    showNaked_ = true;
    print("Naked edges shown in magenta. ShowEdgesOff hides them.");
    return true;
  }
  if (l == "showedgesoff") {
    showNaked_ = false;
    print("Naked edges hidden");
    return true;
  }
  if (l == "curvaturegraph") {
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Curve) curvatureOn_.insert(id), ++n;
    print(n ? "Curvature graph on for " + std::to_string(n) + " curve(s). CurvatureGraphOff hides it."
            : "Select curves first, then CurvatureGraph");
    return true;
  }
  if (l == "curvaturegraphoff") {
    curvatureOn_.clear();
    print("Curvature graph off");
    return true;
  }
  if (l.rfind("setdisplaymode", 0) != 0) return false;
  auto& o = views_[activeView_].opt;
  std::string mode = l.size() > 14 ? l.substr(15) : "";
  if (mode.rfind("w", 0) == 0) o.shaded = false, o.rendered = false, o.xray = false;
  else if (mode.rfind("s", 0) == 0) o.shaded = true, o.rendered = false, o.xray = false;
  else if (mode.rfind("r", 0) == 0) o.shaded = true, o.rendered = true, o.xray = false;
  else if (mode.rfind("g", 0) == 0 || mode.rfind("x", 0) == 0) o.shaded = true, o.rendered = false, o.xray = true;
  else {
    print("SetDisplayMode Wireframe, Shaded, Rendered, Ghosted or XRay (for the active view)");
    return true;
  }
  return true;
}

std::vector<render::OverlayLine> App::curvatureOverlay() {
  std::vector<render::OverlayLine> out;
  if (showNaked_) {
    // Edges used by one face only, sampled as short lines. Cached per object revision.
    for (auto id : doc_.objectIds()) {
      auto o = doc_.get(id);
      if (!o || !doc_.isVisible(*o) || o->kind() == GeomKind::Curve || o->kind() == GeomKind::Point) continue;
      auto& cache = nakedCache_[id];
      if (cache.first != o->revision || cache.second.empty()) {
        cache.first = o->revision;
        cache.second.clear();
        try {
          for (auto& w : srf::dupBorder(o->shape)) {
            BRepAdaptor_CompCurve cc(TopoDS::Wire(w));
            const int N = 60;
            gp_Pnt prev = cc.Value(cc.FirstParameter());
            for (int i = 1; i <= N; ++i) {
              gp_Pnt q = cc.Value(cc.FirstParameter() + (cc.LastParameter() - cc.FirstParameter()) * i / N);
              cache.second.push_back({Vec3{prev.X(), prev.Y(), prev.Z()}, Vec3{q.X(), q.Y(), q.Z()}, Color{230, 0, 200}});
              prev = q;
            }
          }
        } catch (const std::exception&) {
        }
      }
      out.insert(out.end(), cache.second.begin(), cache.second.end());
    }
  }
  for (auto it = curvatureOn_.begin(); it != curvatureOn_.end();) {
    auto o = doc_.get(*it);
    if (!o) {
      it = curvatureOn_.erase(it);
      continue;
    }
    try {
      // Scale the comb so its tallest tooth is about a fifth of the curve's size.
      auto comb = srf::curvatureComb(o->shape, 80, 1.0);
      double maxLen = 0;
      for (auto& [p, q] : comb) maxLen = std::max(maxLen, (q - p).length());
      double size = geom::boundingBox(o->shape, true).diagonal();
      double k = maxLen > 1e-12 ? size * 0.2 / maxLen : 1.0;
      Vec3 prevTip;
      for (std::size_t i = 0; i < comb.size(); ++i) {
        Vec3 tip = comb[i].first + (comb[i].second - comb[i].first) * k;
        out.push_back({comb[i].first, tip, Color{200, 40, 160}});
        if (i) out.push_back({prevTip, tip, Color{200, 40, 160}});
        prevTip = tip;
      }
    } catch (const std::exception&) {
    }
    ++it;
  }
  return out;
}

void App::pointsUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph,
                       bool hovered) {
  // Forget objects that are gone.
  for (auto it = pointsOn_.begin(); it != pointsOn_.end();)
    it = doc_.get(*it) ? std::next(it) : pointsOn_.erase(it);
  for (auto it = cpSel_.begin(); it != cpSel_.end();)
    it = pointsOn_.count(it->first) ? std::next(it) : cpSel_.erase(it);
  if (cpDrag_.view != index && cpDrag_.active) return;
  if (!cpDrag_.active) cpHover_ = false;
  if (pointsOn_.empty() || session_.status() == CommandSession::Status::Collecting) return;

  ImGuiIO& io = ImGui::GetIO();
  ImVec2 m = io.MousePos;
  double mx = (m.x - p0.x) * scale, my = (m.y - p0.y) * scale;

  if (!cpDrag_.active && hovered) {
    // The control point under the cursor, if any.
    std::pair<ObjectId, int> best{kNoObject, -1};
    Vec3 bestP;
    double bd = 7.0 * uiPx();
    for (auto id : pointsOn_) {
      auto* net = controlNet(id);
      if (!net) continue;
      for (int i = 0; i < int(net->points.size()); ++i) {
        double sx, sy;
        if (!v.cam.project(net->points[i], pw, ph, sx, sy)) continue;
        double d = std::hypot(p0.x + sx / scale - m.x, p0.y + sy / scale - m.y);
        if (d < bd) bd = d, best = {id, i}, bestP = net->points[i];
      }
    }
    cpHover_ = best.first != kNoObject;
    if (cpHover_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      bool picked = cpSel_.count(best) != 0;
      if (io.KeyCtrl) cpSel_.erase(best);
      else if (io.KeyShift) cpSel_.insert(best);
      else if (!picked) {
        cpSel_.clear();
        cpSel_.insert(best);
      }
      if (!io.KeyCtrl) {
        // Start a drag of the picked points on the construction plane through this point.
        Plane cp = v.cam.cplane();
        cpDrag_.active = true;
        cpDrag_.view = index;
        cpDrag_.anchor = bestP;
        cpDrag_.delta = {};
        cpDrag_.plane = Plane{bestP, cp.xAxis, cp.yAxis};
        cpDrag_.pressAt = m;
        activeView_ = index;
      }
    }
    // A click on empty space (no point) clears the picked points.
    if (!cpHover_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift && !io.KeyCtrl) cpSel_.clear();
  }
  if (!cpDrag_.active) return;
  cpHover_ = true;
  // hoverSnap_ already has snaps, ortho, the Tab lock and the elevator in it.
  if (io.KeyCtrl && !aids_.elevator && std::hypot(m.x - dragStart_.x, m.y - dragStart_.y) > 0) {
    aids_.elevator = hoverSnap_.point;
    aids_.elevatorAxis = v.cam.cplane().normal();
  } else if (!io.KeyCtrl && aids_.elevator) {
    aids_.elevator.reset();
  }
  cpDrag_.delta = hoverSnap_.point - cpDrag_.anchor;
  if (std::hypot(m.x - cpDrag_.pressAt.x, m.y - cpDrag_.pressAt.y) <= 3) cpDrag_.delta = {};
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    cpDrag_.active = false;
    if (cpDrag_.delta.length() < 1e-9) return;
    moveControlPointsBy(cpDrag_.delta, true);
    cpDrag_.delta = {};
  }
}

// Move the picked control points by a vector, as one undo step.
void App::moveControlPointsBy(const Vec3& delta, bool say) {
  std::map<ObjectId, std::vector<int>> byObject;
  for (auto& [id, i] : cpSel_) byObject[id].push_back(i);
  try {
    Transaction t(doc_, "Move control points");
    for (auto& [id, idx] : byObject) {
      Object o = *doc_.get(id);
      o.shape = srf::moveControlPoints(o.shape, idx, delta);
      o.names = {};
      o.history.reset();  // an output edited by hand no longer follows its inputs
      doc_.replace(id, o);
    }
    // What was made from these with history follows them.
    std::set<ObjectId> moved;
    for (auto& [id, idx] : byObject) moved.insert(id);
    history::update(doc_, moved, [this](const std::string& m) { print(m); });
    annotation::refresh(doc_, moved);
    double d = delta.length();
    char buf[96];
    std::snprintf(buf, sizeof buf, "Moved %d control point%s by %.3f mm", int(cpSel_.size()),
                  cpSel_.size() == 1 ? "" : "s", d);
    if (say) print(buf);
  } catch (const std::exception& e) {
    print(std::string("Could not move the control points: ") + e.what());
  }
}

void App::pointsDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                     std::uint32_t ph) {
  if (pointsOn_.empty()) return;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  bool dragging = cpDrag_.active && cpDrag_.delta.length() > 0;
  for (auto id : pointsOn_) {
    auto* net = controlNet(id);
    if (!net) continue;
    std::vector<Vec3> pts = net->points;
    if (dragging)
      for (auto& [sid, i] : cpSel_)
        if (sid == id && i < int(pts.size())) pts[i] = pts[i] + cpDrag_.delta;
    // Control polygon.
    ImU32 line = IM_COL32(90, 90, 110, 200);
    auto seg = [&](int a, int b) {
      ImVec2 qa, qb;
      if (proj(pts[a], qa) && proj(pts[b], qb)) dl->AddLine(qa, qb, line, 1.0f);
    };
    if (net->uCount == 0) {
      for (int i = 0; i + 1 < int(pts.size()); ++i) seg(i, i + 1);
    } else {
      int nu = net->uCount, nv = net->vCount;
      for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
          if (j + 1 < nv) seg(i * nv + j, i * nv + j + 1);
          if (i + 1 < nu) seg(i * nv + j, (i + 1) * nv + j);
        }
    }
    for (int i = 0; i < int(pts.size()); ++i) {
      ImVec2 q;
      if (!proj(pts[i], q)) continue;
      bool sel = cpSel_.count({id, i}) != 0;
      float r = (sel ? 4.0f : 3.0f) * uiPx();
      dl->AddRectFilled({q.x - r, q.y - r}, {q.x + r, q.y + r}, sel ? IM_COL32(255, 220, 40, 255) : IM_COL32(250, 250, 250, 255));
      dl->AddRect({q.x - r - 1, q.y - r - 1}, {q.x + r + 1, q.y + r + 1}, IM_COL32(20, 20, 20, 255));
    }
  }
  (void)index;
}

}  // namespace ak::app
