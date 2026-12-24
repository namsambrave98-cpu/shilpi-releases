// The views as panes that split, close and float; guides and SmartTrack; construction planes that
// travel with an object; named construction planes; words for scripts (Pause, Enter, SetRedrawOff);
// window layouts, pictures of the whole screen, and the smaller view commands.
#include "app.hpp"
#include "properties_panel.hpp"
#include "file_dialog.hpp"

#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layouts.hpp>
#include <akriti/mesh.hpp>
#include <akriti/render/detail.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/positions.hpp>
#include <akriti/sections.hpp>
#include <akriti/surfaces.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <BRepCheck_Analyzer.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <tuple>

namespace ak::app {

namespace {
constexpr double kPi = 3.14159265358979323846;
std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string num(double x) {
  char b[40];
  std::snprintf(b, sizeof b, "%.6g", x);
  return b;
}
bool same(double a, double b) { return std::abs(a - b) < 1e-9; }
std::string planeText(const Plane& p) {
  std::ostringstream s;
  s.precision(17);
  for (const Vec3& v : {p.origin, p.xAxis, p.yAxis}) s << v.x << ' ' << v.y << ' ' << v.z << ' ';
  return s.str();
}
bool readPlane(std::istream& s, Plane& p) {
  return bool(s >> p.origin.x >> p.origin.y >> p.origin.z >> p.xAxis.x >> p.xAxis.y >> p.xAxis.z >> p.yAxis.x >> p.yAxis.y >> p.yAxis.z);
}
Vec3 at(const gp_Trsf& t, const Vec3& v) {
  const gp_Pnt q = gp_Pnt(v.x, v.y, v.z).Transformed(t);
  return {q.X(), q.Y(), q.Z()};
}
Plane at(const gp_Trsf& t, const Plane& p) {
  Plane q;
  q.origin = at(t, p.origin);
  q.xAxis = (at(t, p.origin + p.xAxis) - q.origin).normalized();
  q.yAxis = (at(t, p.origin + p.yAxis) - q.origin).normalized();
  return q;
}
}  // namespace

// ---- panes ------------------------------------------------------------------------------------

void App::resetPanes(int count) {
  panes_.clear();
  if (count == 3) panes_ = {{0, 0, 0, 0.5, 0.5, false, {}, {}}, {1, 0, 0.5, 0.5, 1, false, {}, {}}, {3, 0.5, 0, 1, 1, false, {}, {}}};
  else {
    static constexpr int order[] = {0, 3, 1, 2};  // Top and Perspective above Front and Right, as Rhino opens now
    for (int i = 0; i < 4; ++i) panes_.push_back({order[i], (i % 2) * 0.5, (i / 2) * 0.5, (i % 2) * 0.5 + 0.5, (i / 2) * 0.5 + 0.5, false, {}, {}});
  }
  if (!paneOf(activeView_) && modelView(activeView_)) activeView_ = 3;
}

App::Pane* App::paneOf(int view) {
  for (auto& p : panes_)
    if (p.view == view) return &p;
  return nullptr;
}

int App::freeView() {
  for (int i = 0; i < int(views_.size()); ++i)
    if (modelView(i) && !paneOf(i)) {
      if (!views_[std::size_t(i)].vr) views_[std::size_t(i)].vr = std::make_unique<render::ViewportRenderer>(gpu_, cache_);
      return i;
    }
  return -1;
}

// The room a pane leaves goes to the panes along one of its sides that fit it exactly.
bool App::closePane(int view) {
  Pane* gone = paneOf(view);
  if (!gone || panes_.size() < 2) return false;
  const Pane g = *gone;
  if (!g.floating) {
    if (std::count_if(panes_.begin(), panes_.end(), [](auto& p) { return !p.floating; }) < 2) return false;
    auto along = [&](double Pane::*edge, double was, double Pane::*from, double Pane::*to, double now) {
      std::vector<Pane*> side;
      double sum = 0;
      for (auto& p : panes_)
        if (!p.floating && p.view != view && same(p.*edge, was) && p.*from > g.*from - 1e-9 && p.*to < g.*to + 1e-9) side.push_back(&p), sum += p.*to - p.*from;
      if (side.empty() || !same(sum, g.*to - g.*from)) return false;
      for (auto* p : side) p->*edge = now;
      return true;
    };
    along(&Pane::x1, g.x0, &Pane::y0, &Pane::y1, g.x1) || along(&Pane::x0, g.x1, &Pane::y0, &Pane::y1, g.x0) || along(&Pane::y1, g.y0, &Pane::x0, &Pane::x1, g.y1) || along(&Pane::y0, g.y1, &Pane::x0, &Pane::x1, g.y0);
  }
  std::erase_if(panes_, [&](auto& p) { return p.view == view; });
  if (maximized_ == view) maximized_ = -1;
  if (activeView_ == view) activeView_ = panes_.back().view;
  return true;
}

bool App::splitPane(int view, bool sideBySide, render::ViewKind kind, bool copy) {
  Pane* p = paneOf(view);
  if (!p) return false;
  const int n = freeView();
  if (n < 0) return print("There are as many views as there can be; close one first"), false;
  ViewPanel &from = views_[std::size_t(view)], &to = views_[std::size_t(n)];
  to.cam = from.cam, to.opt = from.opt, to.locked = false;
  to.camUndo.clear(), to.camRedo.clear();
  if (!copy) to.cam.setView(kind), to.cam.parallel = false, to.cam.customCPlane.reset(), to.fitPending = true;
  to.title = render::viewName(to.cam.kind);
  Pane q = *p;
  q.view = n;
  if (sideBySide) q.x0 = p->x1 = (p->x0 + p->x1) / 2;
  else q.y0 = p->y1 = (p->y0 + p->y1) / 2;
  panes_.push_back(q);
  maximized_ = -1;
  activeView_ = n;
  return true;
}

void App::drawPanes(const ImVec2& pos, const ImVec2& size) {
  const ImGuiIO& io = ImGui::GetIO();
  auto px = [&](double f) { return pos.x + std::floor(size.x * float(f)); };
  auto py = [&](double f) { return pos.y + std::floor(size.y * float(f)); };
  // A border between views under the mouse can be dragged; the views do not see the mouse then.
  if (barDrag_) {
    const double now = std::clamp(barHot_ == 0 ? (io.MousePos.x - pos.x) / size.x : (io.MousePos.y - pos.y) / size.y, 0.05f, 0.95f);
    double lo = 0.05, hi = 0.95;
    for (auto& p : panes_) {
      if (p.floating) continue;
      const double a = barHot_ == 0 ? p.x0 : p.y0, b = barHot_ == 0 ? p.x1 : p.y1;
      if (same(b, barAt_)) lo = std::max(lo, a + 0.06);
      if (same(a, barAt_)) hi = std::min(hi, b - 0.06);
    }
    const double to = std::clamp(now, lo, std::max(lo, hi));
    for (auto& p : panes_) {
      if (p.floating) continue;
      double &a = barHot_ == 0 ? p.x0 : p.y0, &b = barHot_ == 0 ? p.x1 : p.y1;
      if (same(b, barAt_)) b = to;
      else if (same(a, barAt_)) a = to;
    }
    barAt_ = to;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) barDrag_ = false;
  } else {
    barHot_ = -1;
    const float near = 4 * uiPx();
    const ImGuiWindow* over = ImGui::GetCurrentContext()->HoveredWindow;
    const bool free = dragButton_ < 0 && !objDrag_.armed && gumball_.active < 0 && !cpDrag_.active && ImGui::GetCurrentContext()->OpenPopupStack.Size == 0 &&
                      (!over || std::string(over->Name).rfind("##view", 0) == 0) && !ImGui::IsAnyMouseDown();
    const bool pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && dragButton_ < 0;
    if (free || pressed)
      for (auto& p : panes_) {
        if (p.floating) continue;
        const float x = px(p.x1), y = py(p.y1);
        if (p.x1 < 1 - 1e-9 && std::abs(io.MousePos.x - x) <= near && io.MousePos.y > py(p.y0) && io.MousePos.y < y) barHot_ = 0, barAt_ = p.x1;
        else if (p.y1 < 1 - 1e-9 && std::abs(io.MousePos.y - y) <= near && io.MousePos.x > px(p.x0) && io.MousePos.x < x) barHot_ = 1, barAt_ = p.y1;
      }
    if (barHot_ >= 0 && over && std::string(over->Name).rfind("##view", 0) != 0) barHot_ = -1;
    if (barHot_ >= 0 && pressed) barDrag_ = true;
  }
  if (barHot_ >= 0) ImGui::SetMouseCursor(barHot_ == 0 ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
  int close = -1;
  for (std::size_t k = 0; k < panes_.size(); ++k) {
    const Pane p = panes_[k];
    ViewPanel& v = views_[std::size_t(p.view)];
    if (!p.floating) {
      v.pos = {px(p.x0), py(p.y0)};
      v.size = {px(p.x1) - v.pos.x, py(p.y1) - v.pos.y};
      viewport(v, p.view);
      continue;
    }
    const std::string name = std::string(render::viewName(v.cam.kind)) + "###float" + std::to_string(p.view);
    ImGui::SetNextWindowPos(p.at, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(p.size, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({160 * uiPx(), 120 * uiPx()}, {10000, 10000});
    bool open = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {2, 2});
    if (ImGui::Begin(name.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
      if (raise_ == name) ImGui::SetWindowFocus(), raise_.clear();
      panes_[k].at = ImGui::GetWindowPos(), panes_[k].size = ImGui::GetWindowSize();
      v.pos = ImGui::GetCursorScreenPos(), v.size = ImGui::GetContentRegionAvail();
      if (v.size.x > 8 && v.size.y > 8) inFloat_ = true, viewport(v, p.view), inFloat_ = false;
    }
    ImGui::End();
    ImGui::PopStyleVar();
    if (!open) close = p.view;
  }
  if (close >= 0) closePane(close);
}

// "x0 y0 x1 y1 floating x y w h Kind;" for each: a window layout keeps this.
std::string App::panesText() const {
  std::ostringstream s;
  s.precision(6);
  for (auto& p : panes_) s << p.x0 << ' ' << p.y0 << ' ' << p.x1 << ' ' << p.y1 << ' ' << int(p.floating) << ' ' << p.at.x << ' ' << p.at.y << ' ' << p.size.x << ' ' << p.size.y << ' ' << render::viewName(views_[std::size_t(p.view)].cam.kind) << ' ';
  return s.str();
}

void App::panesFrom(const std::string& text) {
  std::istringstream s(text);
  std::vector<std::pair<Pane, std::string>> want;
  Pane p;
  std::string kind;
  int f = 0;
  while (s >> p.x0 >> p.y0 >> p.x1 >> p.y1 >> f >> p.at.x >> p.at.y >> p.size.x >> p.size.y >> kind) p.floating = f != 0, want.push_back({p, kind});
  if (want.empty() || want.size() > 10 || std::none_of(want.begin(), want.end(), [](auto& w) { return !w.first.floating; })) return;
  // Views already looking that way keep their camera.
  const auto old = panes_;
  std::vector<Pane> now;
  for (auto& [q, k] : want) {
    q.view = -1;
    for (auto& o : old)
      if (render::viewName(views_[std::size_t(o.view)].cam.kind) == k && std::none_of(now.begin(), now.end(), [&](auto& n) { return n.view == o.view; })) {
        q.view = o.view;
        break;
      }
    now.push_back(q);
  }
  panes_.clear();
  for (auto& q : now)
    if (q.view >= 0) panes_.push_back(q);
  for (std::size_t i = 0; i < now.size(); ++i) {
    if (now[i].view >= 0) continue;
    now[i].view = freeView();
    if (now[i].view < 0) continue;
    auto& v = views_[std::size_t(now[i].view)];
    v.opt = views_[std::size_t(old.front().view)].opt;
    v.cam.setView(render::viewFromName(want[i].second)), v.title = want[i].second, v.fitPending = true;
    panes_.push_back(now[i]);
  }
  std::stable_sort(panes_.begin(), panes_.end(), [](auto& a, auto& b) { return std::tie(a.floating, a.y0, a.x0) < std::tie(b.floating, b.y0, b.x0); });
  maximized_ = -1;
  if (!paneOf(activeView_) && modelView(activeView_)) activeView_ = panes_.back().view;
}

std::string App::windowLayout() const {
  std::ostringstream s;
  s << int(leftBar_) << ' ' << int(rightBar_) << ' ' << int(snapBar_) << ' ' << int(viewTabs_) << ' ' << int(showNodes_) << ' ' << cmdRows_ << ' ' << rightWidth_ << ' ' << panesText();
  return s.str();
}

void App::useWindowLayout(const std::string& text) {
  std::istringstream s(text);
  int l = 1, r = 1, b = 1, t = 1, n = 0;
  double rows = 3, w = 300;
  if (!(s >> l >> r >> b >> t >> n >> rows >> w)) return print("That window layout could not be read");
  leftBar_ = l, rightBar_ = r, snapBar_ = b, viewTabs_ = t, showNodes_ = n;
  cmdRows_ = std::clamp(rows, 0.0, 40.0), rightWidth_ = std::clamp(w, 150.0, 2000.0);
  std::string rest;
  std::getline(s, rest);
  panesFrom(rest);
}

// ---- guides and tracking ------------------------------------------------------------------------

std::vector<std::pair<Vec3, Vec3>> App::guides() const {
  std::vector<std::pair<Vec3, Vec3>> out;
  const auto& notes = doc_.state().notes;
  if (auto it = notes.find("guides"); it != notes.end()) {
    std::istringstream s(it->second);
    Vec3 a, d;
    while (s >> a.x >> a.y >> a.z >> d.x >> d.y >> d.z) out.push_back({a, d});
  }
  return out;
}

// Holds the cursor on a guide or a tracking line near it on screen, or where two of them cross.
bool App::holdOnLines(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  heldBy_ = {};
  struct L {
    Vec3 a, d, at;
    double off;
    bool guide, tanPerp;
  };
  std::vector<L> on;
  const render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  const double reach = snaps_.radiusPx * uiPx();
  auto offBy = [&](const Vec3& p) {
    double sx, sy;
    return v.cam.project(p, pw, ph, sx, sy) ? std::hypot(sx - mx, sy - my) : 1e300;
  };
  auto test = [&](const Vec3& a, const Vec3& d, bool guide, bool tanPerp = false) {
    // The point of the line nearest the line of sight.
    const Vec3 w = a - ray.origin;
    const double b = d.dot(ray.dir), den = 1 - b * b;
    if (den < 1e-9) return;
    const Vec3 at = a + d * ((b * ray.dir.dot(w) - d.dot(w)) / den);
    if (const double off = offBy(at); off < reach) on.push_back({a, d, at, off, guide, tanPerp});
  };
  for (auto& [a, d] : guides()) test(a, d, true);
  if (smartTrack_) {
    const Plane cp = v.cam.cplane();
    if (prefs_.smartOrigin) test(cp.origin, cp.xAxis, false), test(cp.origin, cp.yAxis, false);
    if (const auto base = trackBase()) {
      if (prefs_.smartOrtho) test(*base, cp.xAxis, false), test(*base, cp.yAxis, false);
      // The tangent and the perpendicular of the curve or edge the last point lies on.
      if (prefs_.smartTanPerp)
        if (const auto t = tangentAt(*base)) {
          test(*base, *t, false, true);
          if (const Vec3 n = cp.normal().cross(*t); n.length() > 1e-6) test(*base, n.normalized(), false, true);
        }
    }
    for (auto& p : smart_) test(p, cp.xAxis, false), test(p, cp.yAxis, false), test(p, cp.normal(), false);
    // From one tracked point towards another.
    for (std::size_t i = 0; i + 1 < smart_.size(); ++i)
      if (const Vec3 d = smart_[i + 1] - smart_[i]; d.length() > 1e-9) test(smart_[i], d.normalized(), false);
  }
  if (on.empty()) return false;
  std::stable_sort(on.begin(), on.end(), [](auto& a, auto& b) { return a.off < b.off; });
  for (std::size_t i = 0; i < on.size(); ++i)
    for (std::size_t j = i + 1; j < on.size(); ++j) {
      const Vec3 n = on[i].d.cross(on[j].d);
      if (n.length() < 1e-6) continue;
      const Vec3 w = on[j].a - on[i].a;
      if (std::abs(w.dot(n)) / n.length() > 1e-6 * (1 + w.length())) continue;
      const Vec3 x = on[i].a + on[i].d * (w.cross(on[j].d).dot(n) / n.dot(n));
      if (offBy(x) > reach) continue;
      heldBy_ = {{{on[i].a, on[i].a + on[i].d}, {on[j].a, on[j].a + on[j].d}}, "Int", x};
      return true;
    }
  heldBy_ = {{{on[0].a, on[0].a + on[0].d}}, on[0].guide ? "Guide" : on[0].tanPerp ? "Tan/Perp" : "Track", on[0].at};
  return true;
}

void App::drawGuides(const ViewPanel& v, const std::function<void(const Vec3&, const Vec3&, unsigned, float)>& line) const {
  (void)v;
  for (auto& [a, d] : guides()) line(a, d, ink(prefs_.colGuide, 190), 1);
  for (auto& [a, b] : heldBy_.lines) line(a, b - a, ink(heldBy_.kind == "Tan/Perp" ? prefs_.colTanPerp : prefs_.colTracking, 220), 1);
}

// Which way the curve or edge through a point runs there; nothing when none passes through it.
std::optional<Vec3> App::tangentAt(const Vec3& p) const {
  for (auto& [id, e] : cache_.entries()) {
    if (!e.mesh || !e.mesh->box.valid()) continue;
    const DisplayMesh& m = *e.mesh;
    const double near = 1e-4 * std::max(1.0, m.box.diagonal());
    if (p.x < m.box.min.x - near || p.y < m.box.min.y - near || p.z < m.box.min.z - near || p.x > m.box.max.x + near ||
        p.y > m.box.max.y + near || p.z > m.box.max.z + near)
      continue;
    for (auto& pl : m.edgePolylines)
      for (std::size_t i = 1; i < pl.size(); ++i) {
        const Vec3 d = pl[i] - pl[i - 1];
        const double l2 = d.dot(d);
        if (l2 < 1e-18) continue;
        const double t = std::clamp((p - pl[i - 1]).dot(d) / l2, 0.0, 1.0);
        if ((pl[i - 1] + d * t - p).length() <= near) return d.normalized();
      }
  }
  return std::nullopt;
}

// ---- construction planes that travel ------------------------------------------------------------

void App::moveMPlanes() {
  if (mplaneSeen_ == doc_.changeCounter()) return;
  mplaneSeen_ = doc_.changeCounter();
  for (auto& [k, text] : doc_.state().notes) {
    if (k.rfind("mplane:", 0) != 0) continue;
    std::istringstream s(text);
    ObjectId id = 0;
    int view = 0;
    std::size_t n = 0;
    Plane cp;
    if (!(s >> id >> view) || !readPlane(s, cp) || !(s >> n) || n > 200 || !modelView(view) || !paneOf(view)) continue;
    std::vector<Vec3> was(n);
    for (auto& p : was) s >> p.x >> p.y >> p.z;
    const auto o = doc_.get(id);
    if (!o) continue;
    if (const auto t = positions::between(was, positions::marks(*o))) views_[std::size_t(view)].cam.customCPlane = at(*t, cp);
  }
}

// ---- every frame ----------------------------------------------------------------------------------

void App::extraFrame() {
  const ImGuiIO& io = ImGui::GetIO();
  // The rest of a script goes on once what it waits for was answered.
  if (waiting_ && session_.status() == CommandSession::Status::Cancelled) waiting_.reset(), redrawOff_ = noEcho_ = false;   // Esc ends the whole macro
  if (waiting_) {
    const bool busy = session_.status() == CommandSession::Status::Collecting;
    if (!busy || (!waiting_->whole && int(session_.answered()) != waiting_->answered)) {
      const std::string rest = waiting_->rest;
      waiting_.reset();
      if (busy) {
        // The command goes on with the lines that follow.
        scripted_ = true;
        std::size_t a = 0;
        while (a < rest.size() && session_.status() == CommandSession::Status::Collecting) {
          const std::size_t b = std::min(rest.find(';', a), rest.size());
          const std::string line = rest.substr(a, b - a);
          a = b + 1;
          if (line.empty()) continue;
          if (scriptWord(line, a < rest.size() ? rest.substr(a) : "")) {
            if (waiting_) break;
            continue;
          }
          runCommandLine(line);
        }
        scripted_ = false;
        if (!waiting_ && a < rest.size()) runCommands(rest.substr(a), true);
      } else {
        runCommands(rest, true);
      }
    }
  }
  if (turning_ >= 0) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || !paneOf(turning_)) turning_ = -1;
    else views_[std::size_t(turning_)].cam.yawDeg += turnSpeed_ * io.DeltaTime, lastActive_ = ImGui::GetTime();
  }
  if (walking_ && (!io.WantTextInput || (cmdActive_ && input_.empty()))) {
    ViewPanel& v = views_[std::size_t(activeView_)];
    if (v.cam.perspective() && !v.locked) {
      const double step = io.DeltaTime * (io.KeyShift ? 4 : 1);
      const double pace = std::max(doc_.boundingBox().valid() ? doc_.boundingBox().diagonal() / 3 : 1500.0, 1.0);
      auto held = [](ImGuiKey k) { return ImGui::IsKeyDown(k) ? 1.0 : 0.0; };
      const double go = held(ImGuiKey_UpArrow) - held(ImGuiKey_DownArrow), turn = held(ImGuiKey_LeftArrow) - held(ImGuiKey_RightArrow), rise = held(ImGuiKey_PageUp) - held(ImGuiKey_PageDown);
      if (go != 0 || rise != 0) {
        Vec3 f = v.cam.forward();
        f.z = 0;
        if (f.length() > 1e-6) v.cam.target += f.normalized() * (go * pace * step);
        v.cam.target.z += rise * pace * step * 0.5;
      }
      if (turn != 0) {  // about the eye, as a head turns
        const Vec3 eye = v.cam.eye();
        v.cam.yawDeg += turn * 60 * step;
        v.cam.target = v.cam.target + (eye - v.cam.eye());
      }
    }
  }
  moveMPlanes();
  // A point rested on for a moment is tracked from; resting on it again lets it go.
  if (smartTrack_ && pointWanted()) {
    const bool on = hoverValid_ && hoverSnap_.snapped && heldBy_.lines.empty();
    if (!on || !smartSeen_ || (*smartSeen_ - hoverSnap_.at).length() > 1e-9) smartSeen_ = on ? std::optional<Vec3>(hoverSnap_.at) : std::nullopt, smartSince_ = ImGui::GetTime();
    else if (smartSince_ > 0 && ImGui::GetTime() - smartSince_ > prefs_.smartDelay / 1000) {
      smartSince_ = 0;
      auto it = std::find_if(smart_.begin(), smart_.end(), [&](auto& p) { return (p - *smartSeen_).length() < 1e-9; });
      if (it != smart_.end()) smart_.erase(it);
      else smart_.push_back(*smartSeen_);
      while (int(smart_.size()) > prefs_.smartMax) smart_.erase(smart_.begin());
    }
    if (smartSeen_ && smartSince_ > 0) lastActive_ = ImGui::GetTime();
  } else if (!pointWanted()) {
    smart_.clear(), smartSeen_.reset();
  }
  // The construction plane follows what is selected.
  for (auto& x : views_) {
    auto same = [](const std::optional<Plane>& p, const std::optional<Plane>& q) {
      return p.has_value() == q.has_value() && (!p || ((p->origin - q->origin).length() + (p->xAxis - q->xAxis).length() + (p->yAxis - q->yAxis).length()) < 1e-9);
    };
    if (same(x.planeSeen, x.cam.customCPlane)) continue;
    x.planeUndo.push_back(x.planeSeen), x.planeRedo.clear(), x.planeSeen = x.cam.customCPlane;
    if (x.planeUndo.size() > 50) x.planeUndo.erase(x.planeUndo.begin());
  }
  if (autoCPlane_ && !autoLocked_ && session_.status() != CommandSession::Status::Collecting) {
    std::set<ObjectId> now(subSel_.begin(), subSel_.end());
    if (now.empty()) now.insert(doc_.selection().begin(), doc_.selection().end());
    if (now != autoSeen_) {
      autoSeen_ = now;
      ViewPanel& v = views_[std::size_t(activeView_)];
      if (now.empty()) v.cam.customCPlane.reset();
      else if (now.size() == 1)
        if (auto o = doc_.get(refObject(*now.begin())); o && !o->annotation) try {
            TopoDS_Shape part = o->shape;
            const ObjectId ref = *now.begin();
            if (ref != o->id && o->kind() != GeomKind::Mesh) {
              int k = 0;
              for (TopExp_Explorer x(o->shape, TopAbs_FACE); x.More(); x.Next())
                if (faceRef(o->id, ++k) == ref) part = x.Current();
            }
            const Vec3 mid = geom::boundingBox(part).center();
            if (o->kind() != GeomKind::Mesh && TopExp_Explorer(part, TopAbs_FACE).More()) {
              const auto f = srf::frameAt(part, mid);
              Plane q;
              q.origin = f.origin;
              q.xAxis = autoMode_ == 0 ? f.xAxis : autoMode_ == 2 ? v.cam.up().cross(f.normal) : std::abs(f.normal.z) < 0.99 ? Vec3{0, 0, 1}.cross(f.normal).normalized() : Vec3{1, 0, 0};
              if ((q.xAxis - f.normal * q.xAxis.dot(f.normal)).length() < 1e-6) q.xAxis = f.xAxis;
              q.xAxis = (q.xAxis - f.normal * q.xAxis.dot(f.normal)).normalized();
              q.yAxis = f.normal.cross(q.xAxis);
              v.cam.customCPlane = q;
            }
          } catch (const std::exception&) {
          }
    }
  }
  // CheckNewObjects: what a command just made is looked over.
  if (checkNew_ && checkSeen_ != doc_.changeCounter() && session_.status() != CommandSession::Status::Collecting) {
    checkSeen_ = doc_.changeCounter();
    int bad = 0;
    std::vector<ObjectId> ids;
    for (auto id : doc_.lastCreated())
      if (auto o = doc_.get(id); o && o->kind() != GeomKind::Mesh && !o->shape.IsNull() && !BRepCheck_Analyzer(o->shape).IsValid()) ++bad, ids.push_back(id);
    if (bad) doc_.selectOnly(ids), print(std::to_string(bad) + (bad == 1 ? " new object has" : " new objects have") + " a flaw and is selected. Check says what is wrong; RepairSolid may put it right.");
  }
}

// Words that only make sense inside a script. `rest`: the lines still to come.
bool App::scriptWord(const std::string& line, const std::string& rest) {
  const std::string h = low(line);
  const bool busy = session_.status() == CommandSession::Status::Collecting;
  if (h == "pause" || h == "multipause") {
    if (!busy) return true;
    waiting_ = Waiting{rest, int(session_.answered()), h == "multipause"};
    focusInput_ = true;
    return true;
  }
  if (h == "enter") return busy ? session_.enter(), true : true;
  if (h == "enterend") {
    for (int k = 0; k < 50 && session_.status() == CommandSession::Status::Collecting; ++k) session_.enter();
    return true;
  }
  if (h == "cancel") return busy ? session_.cancel(), true : true;
  if (h == "echo" || h == "noecho") return noEcho_ = h == "noecho", true;
  if (h == "setredrawoff" || h == "setredrawon") return redrawOff_ = h == "setredrawoff", true;
  // A line that starts a command and goes on over the next lines: "Line Pause".
  if (!busy && (h.size() > 6 && h.compare(h.size() - 6, 6, " pause") == 0)) {
    runCommandLine(line.substr(0, line.size() - 6));
    if (session_.status() == CommandSession::Status::Collecting) waiting_ = Waiting{rest, int(session_.answered()), false}, focusInput_ = true;
    return true;
  }
  return false;
}

// ---- the commands -----------------------------------------------------------------------------------

bool App::extraCommand(const std::string& line) {
  std::vector<std::string> w;
  {
    std::stringstream ss(line);
    for (std::string t; ss >> t;) w.push_back(t);
  }
  if (w.empty()) return false;
  const std::string h = low(w[0]), a = w.size() > 1 ? low(w[1]) : "";
  std::string rest;
  if (const auto k = line.find(' '); k != std::string::npos) rest = line.substr(k + 1);
  std::string name;
  for (std::size_t i = 2; i < w.size(); ++i) name += (name.empty() ? "" : " ") + w[i];
  auto say = [&](const std::string& s) { return print(s), true; };
  auto flip = [&](bool& f, const std::string& what) {
    f = a == "on" || a == "yes" ? true : a == "off" || a == "no" ? false : !f;
    print(what + (f ? " on" : " off"));
    savePrefs();
    return true;
  };
  auto value = [&](std::size_t i, double def) {
    if (i >= w.size()) return def;
    char* e = nullptr;
    const double d = std::strtod(w[i].c_str(), &e);
    return e && *e == 0 ? d : def;
  };
  ViewPanel& v = views_[std::size_t(activeView_)];
  const double aspect = v.size.y > 1 ? double(v.size.x) / v.size.y : 1.5;

  // ---- view windows
  if (h == "3view") return resetPanes(3), maximized_ = -1, zoomExtentsAll(), true;
  if (h == "splitviewporthorizontal" || h == "splitviewportvertical" || h == "newviewport" || h == "newfloatingviewport" || h == "closeviewport" || h == "togglefloatingviewport" ||
      h == "nextviewporttotop" || h == "bringviewporttotop" || h == "pushviewporttoback") {
    if (!modelView(activeView_)) return say("This works on the views of the model; leave the layout first");
    if (h == "splitviewporthorizontal" || h == "splitviewportvertical") {
      if (auto* p = paneOf(activeView_); p && p->floating) return say("A view in its own window cannot be split; ToggleFloatingViewport puts it back first");
      return splitPane(activeView_, h == "splitviewportvertical", render::ViewKind::Top, true), true;
    }
    if (h == "newviewport") {
      Pane* p = paneOf(activeView_);
      int from = activeView_;
      if (!p || p->floating)
        for (auto& q : panes_)
          if (!q.floating) from = q.view;
      return splitPane(from, true, render::ViewKind::Top, false), true;
    }
    if (h == "closeviewport") {
      if (!closePane(activeView_)) return say("The last view stays open. 4View brings the four views back.");
      return true;
    }
    if (h == "newfloatingviewport" || h == "togglefloatingviewport") {
      const float u = uiPx();
      const ImVec2 at{v.pos.x + 40 * u, v.pos.y + 40 * u}, size{std::max(v.size.x * 0.8f, 320 * u), std::max(v.size.y * 0.8f, 240 * u)};
      if (h == "newfloatingviewport") {
        const int n = freeView();
        if (n < 0) return say("There are as many views as there can be; close one first");
        auto& x = views_[std::size_t(n)];
        x.cam = v.cam, x.opt = v.opt, x.locked = false, x.title = v.title, x.camUndo.clear(), x.camRedo.clear();
        panes_.push_back({n, 0, 0, 1, 1, true, at, size});
        maximized_ = -1, activeView_ = n;
        return true;
      }
      Pane* p = paneOf(activeView_);
      const int me = activeView_;
      if (p && !p->floating) {
        if (!closePane(me)) return say("The last view stays where it is");
        panes_.push_back({me, 0, 0, 1, 1, true, at, size});
        activeView_ = me;
        return true;
      }
      // Back among the others: beside the widest of them.
      std::erase_if(panes_, [&](auto& q) { return q.view == me; });
      Pane* wide = nullptr;
      for (auto& q : panes_)
        if (!q.floating && (!wide || (q.x1 - q.x0) * (q.y1 - q.y0) > (wide->x1 - wide->x0) * (wide->y1 - wide->y0))) wide = &q;
      if (!wide) return resetPanes(), true;
      Pane q = *wide;
      q.view = me;
      if (q.x1 - q.x0 >= q.y1 - q.y0) q.x0 = wide->x1 = (wide->x0 + wide->x1) / 2;
      else q.y0 = wide->y1 = (wide->y0 + wide->y1) / 2;
      panes_.push_back(q);
      activeView_ = me;
      return true;
    }
    std::vector<int> fl;
    for (auto& p : panes_)
      if (p.floating) fl.push_back(p.view);
    if (fl.empty()) return say("No view is in its own window (NewFloatingViewport opens one)");
    int to = activeView_;
    if (h != "bringviewporttotop" || !paneOf(activeView_)->floating) {
      auto it = std::upper_bound(fl.begin(), fl.end(), activeView_);
      to = it == fl.end() ? fl.front() : *it;
    }
    raise_ = std::string(render::viewName(views_[std::size_t(to)].cam.kind)) + "###float" + std::to_string(to);
    activeView_ = to;
    return true;
  }
  if (h == "viewportproperties" && a == "projection" && w.size() > 2) return viewCommand(low(w[2]).rfind("par", 0) == 0 ? "Parallel" : "Perspective");
  if (h == "viewportproperties") return showViewProps_ = true, true;
  if (h == "copyviewporttodetail") {
    // The camera of a model view goes to the details picked on the page, or to every detail there.
    const auto ctx = doc_.view();
    if (!ctx.layout) return say("Open a layout first; the view goes to its details");
    int from = -1;
    for (auto& p : panes_)
      if (low(render::viewName(views_[std::size_t(p.view)].cam.kind)) == a) from = p.view;
    if (from < 0) return say("CopyViewportToDetail Top, Front, Right or Perspective, with the details selected");
    int n = 0;
    for (auto& was : layouts::detailsOn(doc_, ctx.layout)) {
      if (!doc_.selection().empty() && !doc_.selection().count(was->id)) continue;
      Object o = *was;
      DetailView d = *o.detail;
      render::storeCamera(views_[std::size_t(from)].cam, {0, 0, 1, 1}, d);
      o.detail = d;
      doc_.replace(was->id, o), ++n;
    }
    return say(std::to_string(n) + (n == 1 ? " detail now looks as " : " details now look as ") + render::viewName(views_[std::size_t(from)].cam.kind));
  }

  // ---- looking
  if (h == "tiltview") {
    const double d = a == "left" ? -value(2, 15) : a == "right" ? value(2, 15) : a == "level" ? 0 : value(1, 1e300);
    if (d > 1e299) return say("TiltView Left, Right, Level, or degrees");
    saveView(v);
    v.cam.rollDeg = a == "level" ? 0 : std::remainder(v.cam.rollDeg + d, 360.0);
    return true;
  }
  if (h == "turntable") {
    if (turning_ >= 0 || a == "off") return turning_ = -1, say("The view stands still again");
    if (v.cam.kind != render::ViewKind::Perspective) return say("Turntable turns a perspective view; make one active first");
    if (const double d = value(1, 20); d != 0) turnSpeed_ = std::clamp(d, -360.0, 360.0);
    saveView(v);
    return turning_ = activeView_, say("Turning. Esc or Turntable again stops it.");
  }
  if (h == "walkabout") {
    if (!v.cam.perspective() && !walking_) return say("WalkAbout works in a perspective view; make one active first");
    walking_ = !walking_;
    return say(walking_ ? "Walking: the arrow keys go and turn, Page Up and Page Down rise and sink, Shift goes faster. WalkAbout again ends it." : "WalkAbout off");
  }
  if (h == "zoomnonmanifold") {
    BBox b;
    for (auto id : doc_.objectIds()) {
      const auto o = doc_.get(id);
      if (!o || !doc_.isVisible(*o) || o->shape.IsNull()) continue;
      if (const auto m = mesh::of(o->shape)) {
        const mesh::Topology t(*m);
        for (auto& e : t.edges)
          if (e.uses.size() > 2) b.add(m->v[std::size_t(t.first[std::size_t(e.a)])]), b.add(m->v[std::size_t(t.first[std::size_t(e.b)])]);
        continue;
      }
      TopTools_IndexedDataMapOfShapeListOfShape map;
      TopExp::MapShapesAndAncestors(o->shape, TopAbs_EDGE, TopAbs_FACE, map);
      for (int i = 1; i <= map.Extent(); ++i)
        if (map(i).Extent() > 2) b.add(geom::boundingBox(map.FindKey(i)));
    }
    if (!b.valid()) return say("No edge here has more than two faces");
    saveView(v);
    v.cam.zoomExtents(b, aspect);
    return true;
  }
  if (h == "zoom1to1calibrate" || h == "zoom1to1") {
    if (h == "zoom1to1calibrate") {
      const double d = value(1, 0);
      if (d <= 0) return say("Hold a ruler to the screen: Zoom1To1Calibrate <width of the whole " AK_APP_NAME " window in mm>");
      screenMm_ = d / std::max(1.f, ImGui::GetMainViewport()->Size.x);
      savePrefs();
      return say("Zoom1To1 now shows things at their real size on this screen");
    }
    if (screenMm_ <= 0) return say("Tell " AK_APP_NAME " the size of the screen first: Zoom1To1Calibrate <width of the window in mm>");
    if (v.cam.perspective()) return say("Zoom1To1 works in parallel views");
    saveView(v);
    v.cam.orthoHeight = v.size.y * screenMm_;
    return true;
  }
  if (h == "flatshade" || h == "showzbuffer") {
    const int mode = h == "flatshade" ? 5 : 6;
    const bool on = v.opt.analysis != mode;
    for (auto& x : views_) {
      x.opt.analysis = on ? mode : 0;
      if (on) x.opt.shaded = true, x.opt.rendered = false, x.opt.curvatureRed = float(1 / std::max(doc_.boundingBox().valid() ? doc_.boundingBox().diagonal() : 1000.0, 1e-3));
    }
    return say(h == "flatshade" ? (on ? "Flat shading: each facet shows. FlatShade again turns it off." : "Flat shading off")
                                : (on ? "Depth: near is light, far is dark. ShowZBuffer again turns it off." : "Depth off"));
  }
  if (h == "refreshshade" || h == "clearallmeshes" || h == "clearanalysismeshes") return cache_.clear(), say("The pictures of every object are made afresh");
  if (h == "screencapturetofile" || h == "screencapturetoclipboard") {
    shotWanted_ = h == "screencapturetofile" ? 1 : 2, shotPath_ = rest;
    lastActive_ = ImGui::GetTime();
    return true;
  }

  // ---- named construction planes, and those that travel
  if (h == "namedcplane") {
    std::string all;
    for (auto& [k, t] : doc_.state().notes)
      if (k.rfind("cplane:", 0) == 0) all += (all.empty() ? "" : ", ") + k.substr(7);
    if (a.empty() || a == "list") return say(all.empty() ? "No named construction planes. NamedCPlane Save <name> keeps this one." : "Named construction planes: " + all);
    if (name.empty()) return say("NamedCPlane Save, Restore or Delete <name>, or List");
    if (a == "save") return doc_.setNote("cplane:" + name, planeText(v.cam.cplane())), say("Saved the construction plane " + name + " (it is kept in the file)");
    const auto it = doc_.state().notes.find("cplane:" + name);
    if (it == doc_.state().notes.end()) return say("No construction plane called " + name);
    if (a == "delete") return doc_.removeNote("cplane:" + name), true;
    if (a != "restore") return say("NamedCPlane Save, Restore or Delete <name>, or List");
    std::istringstream s(it->second);
    Plane p;
    if (!readPlane(s, p)) return say("That construction plane could not be read");
    v.cam.customCPlane = p;
    return true;
  }
  if (h == "saveclippingsectioncplanes" || h == "saveclippingsectionviews") {
    int n = 0;
    for (auto id : doc_.objectIds()) {
      const auto o = doc_.get(id);
      if (!o || !clip::isClippingPlane(*o) || (!doc_.selection().empty() && !doc_.selection().count(id))) continue;
      const Plane p = sections::frameOf(clip::planeOf(*o));
      const std::string called = o->name.empty() ? "Section " + std::to_string(++n) : (++n, o->name);
      if (h == "saveclippingsectioncplanes") {
        doc_.setNote("cplane:" + called, planeText(p));
        continue;
      }
      render::Camera c = v.cam;
      if (c.kind != render::ViewKind::Perspective) c.setView(render::ViewKind::Perspective);
      c.parallel = true;
      const Vec3 z = p.normal();
      c.yawDeg = std::atan2(z.y, z.x) * 180 / kPi, c.pitchDeg = std::clamp(std::asin(std::clamp(z.z, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
      c.target = p.origin, c.orthoHeight = std::max(geom::boundingBox(o->shape).diagonal(), 1.0);
      doc_.setNote("view:" + called, saveCameraText(c));
    }
    if (!n) return say("There is no clipping plane");
    return say(std::to_string(n) + (h == "saveclippingsectioncplanes" ? " construction planes saved (NamedCPlane Restore <name>)" : " views saved (NamedView Restore <name>)"));
  }
  if (h == "mplane") {
    if (a == "detach" || a == "off") {
      std::vector<std::string> gone;
      for (auto& [k, t] : doc_.state().notes)
        if (k.rfind("mplane:", 0) == 0 && (name.empty() || k == "mplane:" + name)) gone.push_back(k);
      for (auto& k : gone) doc_.removeNote(k);
      return say(gone.empty() ? "No construction plane follows an object" : "The construction plane stays where it is now");
    }
    if (!a.empty() && a != "attach") return say("MPlane Attach, with one object selected, or MPlane Detach");
    if (doc_.selection().size() != 1) return say("Select one object; this view's construction plane will then move and turn with it");
    if (!modelView(activeView_)) return say("Make a view of the model active first");
    const ObjectId id = *doc_.selection().begin();
    const auto pts = positions::marks(*doc_.get(id));
    if (pts.empty()) return say("A construction plane cannot follow that object");
    std::ostringstream s;
    s.precision(17);
    s << id << ' ' << activeView_ << ' ' << planeText(v.cam.cplane()) << pts.size();
    for (auto& p : pts) s << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    doc_.setNote("mplane:" + std::to_string(activeView_), s.str());
    return say("The construction plane of this view now moves with the object. MPlane Detach ends it.");
  }
  if (h == "autoaligncplane") {
    auto is = [&](const char* word) { return !a.empty() && std::string(word).rfind(a.substr(0, a.find('=')), 0) == 0; };
    if (is("locked")) {
      if (!autoCPlane_) return say("AutoAlignCPlane is off, so there is nothing to lock");
      if (autoLocked_ = !autoLocked_; !autoLocked_) autoSeen_.clear();
      return say(autoLocked_ ? "The construction plane stays where it is until you unlock it" : "The construction plane follows what is picked again");
    }
    if (is("mode")) {
      const std::string to = a.find('=') != std::string::npos ? a.substr(a.find('=') + 1) : low(name);
      const int now = to.empty() || to[0] == 'c' ? (autoMode_ + 1) % 3 : to[0] == 'o' ? 0 : to[0] == 'w' ? 1 : to[0] == 'v' ? 2 : -1;
      if (now < 0) return say("AutoAlignCPlane Mode Object, World, View or Cycle");
      autoMode_ = now, autoSeen_.clear();
      savePrefs();
      static const char* what[] = {"with the object's own directions", "with x and y nearest the world's", "with y up on the screen"};
      return say(std::string("The construction plane follows what is picked ") + what[now]);
    }
    autoSeen_.clear(), autoLocked_ = false;
    return flip(autoCPlane_, "The construction plane follows the selected object or face:");
  }
  if (h == "cplane" && !a.empty()) {
    if (a == "undo" || a == "redo") {
      auto& from = a == "undo" ? v.planeUndo : v.planeRedo;
      if (from.empty()) return say(a == "undo" ? "No earlier construction plane in this view" : "No later construction plane in this view");
      (a == "undo" ? v.planeRedo : v.planeUndo).push_back(v.cam.customCPlane);
      v.cam.customCPlane = v.planeSeen = from.back();
      from.pop_back();
      return true;
    }
    const std::string side = a == "world" ? low(name.empty() ? "top" : name) : "";
    if (side == "top") return v.cam.customCPlane = Plane::worldXY(), true;
    if (side == "front") return v.cam.customCPlane = Plane::worldXZ(), true;
    if (side == "right") return v.cam.customCPlane = Plane::worldYZ(), true;
    if (side == "bottom" || side == "back" || side == "left") {   // looked at from behind: x the other way
      Plane p = side == "bottom" ? Plane::worldXY() : side == "back" ? Plane::worldXZ() : Plane::worldYZ();
      side == "bottom" ? p.yAxis = p.yAxis * -1 : p.xAxis = p.xAxis * -1;
      return v.cam.customCPlane = p, true;
    }
    for (auto& [word, command] : {std::pair{"object", "CPlaneObject"}, {"surface", "CPlaneObject"}, {"curve", "CPlaneObject"}, {"3point", "CPlane3Pt"}, {"elevation", "CPlaneElevation"}, {"origin", "CPlaneOrigin"}})
      if (a == word) return startCommand(command), true;
  }

  // ---- switches
  if (h == "smarttrack") return flip(smartTrack_, "SmartTrack");
  if (h == "orthosnaptocplanez") return flip(orthoUp_, "Ortho also holds square to the construction plane:");
  if (h == "snaptomeshes" || h == "snaptomeshobject") return flip(snaps_.meshes, "Snapping to meshes");
  if (h == "checknewobjects") return checkSeen_ = doc_.changeCounter(), flip(checkNew_, "Checking new objects");
  if (h == "cullcontrolpolygon") return flip(cullPoints_, "Hiding control points that face away:");
  if (h == "selectionfiltervertices") return flip(selFilter_.vertices, "Vertex picking");
  if (h == "dragstrength") {
    const double d = value(1, 0);
    if (d <= 0 || d > 1000) return say("DragStrength <1 to 1000>: how far dragged objects go, in percent of the mouse. Now " + num(dragStrength_));
    dragStrength_ = d;
    savePrefs();
    return true;
  }
  if (h == "dragmode") {
    static const char* modes[] = {"cplane", "world", "view"};
    for (int k = 0; k < 3; ++k)
      if (a == modes[k]) return dragMode_ = k, savePrefs(), say(std::string("Dragged objects stay level with ") + (k == 0 ? "the construction plane" : k == 1 ? "the world XY plane" : "the screen"));
    return say("DragMode CPlane, World or View");
  }

  if (h == "selcontrolpoint") {
    if (pointsOn_.empty()) return say("No control points are on (PointsOn shows them)");
    for (auto id : pointsOn_)
      if (auto* n = controlNet(id))
        for (int k = 0; k < int(n->points.size()); ++k)
          if (!hiddenPoints_.count({id, k})) cpSel_.insert({id, k});
    return say(std::to_string(cpSel_.size()) + " control points picked");
  }
  if (h == "gradientview") return flip(gradient_, "Shaded backdrop");
  if (h == "openurl") {
    if (rest.rfind("https://", 0) != 0 && rest.rfind("http://", 0) != 0) return say("OpenURL https://...: opens the page in your browser");
    return openWithSystem(rest), true;
  }
  if (h == "fileexplorer") {
    if (currentPath_.empty()) return say("Save the file first; FileExplorer then opens its folder");
    return openWithSystem(std::filesystem::path(currentPath_).parent_path().string()), true;
  }

  // ---- windows and scripts
  if (h == "windowlayout" || h == "savewindowlayout") {
    const bool save = h == "savewindowlayout" || a == "save";
    const std::string n = h == "savewindowlayout" || (a != "save" && a != "restore" && a != "delete" && a != "list") ? rest : name;
    if (save) {
      if (n.empty() || n.find('=') != std::string::npos) return say("Give the layout a name: SaveWindowLayout <name>");
      windowLayouts_[n] = windowLayout();
      return savePrefs(), say("Saved the window layout " + n);
    }
    std::string all;
    for (auto& [k, t] : windowLayouts_) all += (all.empty() ? "" : ", ") + k;
    if (n.empty()) return say(all.empty() ? "No window layouts are saved (SaveWindowLayout <name>)" : "Window layouts: " + all + ". WindowLayout <name> brings one back.");
    const auto it = windowLayouts_.find(n);
    if (it == windowLayouts_.end()) return say("No window layout called " + n);
    if (a == "delete") return windowLayouts_.erase(it), savePrefs(), true;
    return useWindowLayout(it->second), savePrefs(), true;
  }
  if (h == "displaycommandprompt" || h == "commandprompt") {
    showPrompt_ = a == "on" ? true : a == "off" ? false : !showPrompt_;
    cmdRows_ = showPrompt_ ? 3 : 0;
    return say(showPrompt_ ? "The command history shows above the prompt" : "Only the prompt itself shows"), savePrefs(), true;
  }
  if (h == "enter" || h == "enterend" || h == "cancel" || h == "pause" || h == "multipause" || h == "echo" || h == "noecho" || h == "setredrawoff" || h == "setredrawon") {
    if (!scripted_ && h != "enter" && h != "cancel" && h != "enterend") return say(w[0] + " is for macros and command files");
    return scriptWord(line, "");
  }
  return false;
}

// ---- windows ----------------------------------------------------------------------------------------

void App::extraWindows() {
  if (!showViewProps_ || !modelView(activeView_)) return;
  const float k = uiPx();
  ViewPanel& v = views_[std::size_t(activeView_)];
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({360 * k, 0}, ImGuiCond_Appearing);
  if (ImGui::Begin("Viewport properties", &showViewProps_, ImGuiWindowFlags_NoCollapse)) propsUi_->viewRows(v);
  ImGui::End();
}

void App::takeScreen(const std::vector<std::uint8_t>& rgba, int w, int h) {
  const int want = shotWanted_;
  shotWanted_ = 0;
  if (rgba.empty()) return print("The picture of the screen could not be made");
  if (want == 2) {
    const std::string trouble = copyPicture(rgba, w, h);
    return print(trouble.empty() ? "Copied a picture of the screen" : trouble);
  }
  const std::string path = shotPath_.empty() ? freePicturePath(AK_APP_NAME " screen") : shotPath_;
  print(render::writePng(path, rgba, w, h) ? "Saved a picture of the screen to " + path : "Could not write " + path);
}

}  // namespace ak::app
