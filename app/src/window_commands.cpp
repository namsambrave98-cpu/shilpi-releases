// More commands the window answers: picking with a circle, a lasso, a fence or a brush, Sketch,
// saved selections, options, autosave and copies of the file, macros, and pictures of a view.
#include "app.hpp"
#include "file_dialog.hpp"
#include "settings.hpp"

#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/modelling.hpp>
#include <akriti/plotting.hpp>
#include <akriti/sections.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/tessellate.hpp>

#if AKRITI_HAVE_PYTHON
#include <akriti/python.hpp>
#endif


#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <misc/cpp/imgui_stdlib.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;

namespace {
std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
constexpr double kPi = 3.14159265358979323846;
using P2 = std::array<double, 2>;
bool insidePoly(const std::vector<P2>& q, double x, double y) {
  bool in = false;
  for (std::size_t i = 0, j = q.size() - 1; i < q.size(); j = i++)
    if ((q[i][1] > y) != (q[j][1] > y) && x < (q[j][0] - q[i][0]) * (y - q[i][1]) / (q[j][1] - q[i][1]) + q[i][0]) in = !in;
  return in;
}
bool segsCross(const P2& a, const P2& b, const P2& c, const P2& d) {
  auto side = [](const P2& p, const P2& q, const P2& r) { return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]); };
  const double s1 = side(a, b, c), s2 = side(a, b, d), s3 = side(c, d, a), s4 = side(c, d, b);
  return ((s1 > 0) != (s2 > 0)) && ((s3 > 0) != (s4 > 0));
}
double toSeg(const P2& p, const P2& a, const P2& b) {
  const double dx = b[0] - a[0], dy = b[1] - a[1], n = dx * dx + dy * dy;
  const double t = n > 0 ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / n, 0.0, 1.0) : 0;
  return std::hypot(a[0] + dx * t - p[0], a[1] + dy * t - p[1]);
}
std::string idList(const std::set<ObjectId>& s) {
  std::string t;
  for (auto id : s) t += (t.empty() ? "" : ",") + std::to_string(id);
  return t;
}
fs::path autosaveFolder() { return settingsFolder() / "autosave"; }
fs::path templateFolder() { return settingsFolder() / "templates"; }
}  // namespace

// ---------------------------------------------------------------- picking with a shape
// The objects a shape on the screen takes. `q` in viewport pixels; a fence and a brush are open lines.
std::vector<ObjectId> App::shapeSelect(const ViewPanel& v, const std::vector<std::array<double, 2>>& q, ShapePick::Kind kind, ShapePick::Mode mode, double reach, std::uint32_t pw, std::uint32_t ph) const {
  using K = ShapePick::Kind;
  using M = ShapePick::Mode;
  if (q.size() < 2) return {};
  const bool open = kind == K::Fence || kind == K::Brush || kind == K::BrushPoints;
  std::set<ObjectId> seen;
  if (open || mode == M::Crossing || mode == M::InvertCrossing) {
    // Faces under the line itself.
    std::vector<P2> along = q;
    if (!open) along.push_back(q.front());
    double run = 0;
    for (std::size_t i = 1; i < along.size(); ++i) {
      const double d = std::hypot(along[i][0] - along[i - 1][0], along[i][1] - along[i - 1][1]);
      run += d;
      if (run < 24 && i + 1 < along.size() && i > 1) continue;
      run = 0;
      const int x = int(along[i][0]), y = int(along[i][1]);
      const int r = std::max(1, int(reach));
      for (auto id : v.vr->pickRect(doc_, v.cam, x - r, y - r, x + r, y + r)) seen.insert(id);
    }
  }
  std::vector<ObjectId> out;
  for (auto& [key, e] : cache_.entries()) {
    const ObjectId id = render::SceneCache::owner(key);
    auto o = doc_.get(id);
    if (!o || !e.mesh || !selectable(*o)) continue;
    if (kind == K::BrushPoints && o->kind() != GeomKind::Point) continue;
    const DisplayMesh& m = *e.mesh;
    bool any = false, all = true, cross = seen.count(id) > 0;
    auto at = [&](const Vec3& p, P2& s) { return v.cam.project(p, pw, ph, s[0], s[1]); };
    auto point = [&](const Vec3& p) {
      P2 s;
      if (!at(p, s)) return void(all = false);
      if (open) {
        for (std::size_t i = 1; i < q.size() && !cross; ++i) cross = toSeg(s, q[i - 1], q[i]) <= reach;
        return;
      }
      const bool in = insidePoly(q, s[0], s[1]);
      any |= in, all &= in;
    };
    auto line = [&](const P2& a, const P2& b) {
      for (std::size_t i = open ? 1 : 0; i < q.size() && !cross; ++i) cross = segsCross(a, b, i ? q[i - 1] : q.back(), q[i]);
    };
    for (auto& pl : m.edgePolylines) {
      P2 was{};
      bool have = false;
      for (auto& p : pl) {
        P2 s;
        const bool ok = at(p, s);
        point(p);
        if (ok && have && !cross && (open || mode == M::Crossing || mode == M::InvertCrossing)) line(was, s);
        was = s, have = ok;
      }
    }
    for (auto& p : m.vertices) point(p);
    for (auto& p : m.meshVertices) {
      point(p);
      if (open ? cross : !all) break;
    }
    const std::size_t n = m.positions.size() / 3, stride = std::max<std::size_t>(1, n / 3000);
    if (!open)
      for (std::size_t i = 0; i < n; i += stride) point(Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]} + m.origin);
    if (m.edgePolylines.empty() && m.vertices.empty() && m.meshVertices.empty() && n == 0) continue;
    const bool window = !open && any && all, touch = cross || any;
    const bool take = open ? cross : mode == M::Window ? window : mode == M::Crossing ? touch : mode == M::InvertWindow ? !touch : !window;
    if (take) out.push_back(id);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

bool App::shapeCommand(const std::string& line) {
  std::stringstream ss(line);
  std::string h, t;
  ss >> h;
  h = low(h);
  using K = ShapePick::Kind;
  using M = ShapePick::Mode;
  static const std::map<std::string, K> kinds = {{"selwindow", K::Rect}, {"selcrossing", K::Rect}, {"selrectangular", K::Rect}, {"selcircular", K::Circle},
                                                 {"selfence", K::Fence}, {"lasso", K::Lasso}, {"selbrush", K::Brush}, {"selbrushpoints", K::BrushPoints}, {"sketch", K::Sketch}};
  auto it = kinds.find(h);
  if (it == kinds.end()) return false;
  if (it->second == K::Sketch && session_.status() == CommandSession::Status::Collecting) session_.cancel();
  shape_ = ShapePick{};
  shape_.kind = it->second;
  shape_.mode = h == "selcrossing" || it->second == K::Lasso ? M::Crossing : M::Window;
  while (ss >> t) {
    t = low(t);
    if (const auto eq = t.find('='); eq != std::string::npos) t = t.substr(eq + 1) == "yes" ? t.substr(0, eq) : t.substr(eq + 1);
    char* e = nullptr;
    const double n = std::strtod(t.c_str(), &e);
    if (e != t.c_str() && *e == 0 && n > 0) shape_.width = std::clamp(n, 2.0, 400.0);
    else if (t == "window") shape_.mode = M::Window;
    else if (t == "crossing") shape_.mode = M::Crossing;
    else if (t == "invertwindow") shape_.mode = M::InvertWindow;
    else if (t == "invertcrossing") shape_.mode = M::InvertCrossing;
    else if (t == "closed") shape_.closed = true;
  }
  print(it->second == K::Rect ? "Drag a rectangle" : it->second == K::Circle ? "Drag from the middle of a circle outwards" : it->second == K::Fence ? "Drag a line across what you want"
        : it->second == K::Lasso ? "Drag round what you want" : it->second == K::Sketch ? "Drag to draw; on a surface the curve lies on it" : "Drag over what you want");
  focusInput_ = true;
  return true;
}

// The left button while a shape is wanted. True: the press belongs to the shape.
bool App::shapeUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered) {
  using K = ShapePick::Kind;
  if (shape_.kind == K::None) return false;
  const ImVec2 m = ImGui::GetIO().MousePos;
  if (shape_.view < 0) {
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) shape_.view = index, shape_.path = {m}, activeView_ = index;
    return shape_.view == index;
  }
  if (shape_.view != index) return false;
  if (std::hypot(m.x - shape_.path.back().x, m.y - shape_.path.back().y) > 1.5f) shape_.path.push_back(m);
  if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return true;
  const ShapePick s = shape_;
  shape_ = ShapePick{};
  auto px = [&](ImVec2 p) { return P2{double(p.x - p0.x) * scale, double(p.y - p0.y) * scale}; };
  const P2 a = px(s.path.front()), b = px(m);
  if (std::hypot(b[0] - a[0], b[1] - a[1]) < 3 && s.path.size() < 4) {
    print("Hold the button down and drag");
    shape_ = s, shape_.view = -1, shape_.path.clear();
    return true;
  }
  std::vector<P2> q;
  if (s.kind == K::Rect) q = {a, {b[0], a[1]}, b, {a[0], b[1]}};
  else if (s.kind == K::Circle) {
    const double r = std::hypot(b[0] - a[0], b[1] - a[1]);
    for (int i = 0; i < 64; ++i) q.push_back({a[0] + r * std::cos(i * 0.09817477), a[1] + r * std::sin(i * 0.09817477)});
  } else {
    for (auto& p : s.path) q.push_back(px(p));
  }
  if (s.kind == K::Sketch) {
    sketchCurve(v, q, s.closed, pw, ph);
    return true;
  }
  const auto ids = shapeSelect(v, q, s.kind, s.mode, s.kind == K::Fence ? 0 : s.width / 2 * scale, pw, ph);
  const ImGuiIO& io = ImGui::GetIO();
  if (commandWantsObjects()) {
    session_.feedObjects(ids);
    for (auto id : ids) doc_.select(id);
  } else {
    for (auto id : withGroups(ids)) doc_.select(id, !io.KeyCtrl);
  }
  print(std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + (io.KeyCtrl && !commandWantsObjects() ? " taken off" : " picked"));
  return true;
}

void App::shapeDraw(int index, ImDrawList* dl) const {
  using K = ShapePick::Kind;
  if (shape_.kind == K::None) return;
  const ImVec2 m = ImGui::GetIO().MousePos;
  const ImU32 line = IM_COL32(60, 100, 200, 230), fill = IM_COL32(60, 100, 200, 40);
  if (shape_.kind == K::Brush || shape_.kind == K::BrushPoints) dl->AddCircle(m, float(shape_.width / 2), line);
  if (shape_.view != index || shape_.path.empty()) return;
  const ImVec2 a = shape_.path.front();
  if (shape_.kind == K::Rect) dl->AddRectFilled(a, m, fill), dl->AddRect(a, m, line);
  else if (shape_.kind == K::Circle) {
    const float r = std::hypot(m.x - a.x, m.y - a.y);
    dl->AddCircleFilled(a, r, fill, 64), dl->AddCircle(a, r, line, 64);
  } else {
    dl->AddPolyline(shape_.path.data(), int(shape_.path.size()), shape_.kind == K::Sketch ? IM_COL32(230, 120, 30, 255) : line, shape_.kind == K::Lasso ? ImDrawFlags_Closed : 0, 1.5f);
  }
}

// A smooth curve along a drag: on the surface it started on, else on the construction plane.
void App::sketchCurve(ViewPanel& v, const std::vector<std::array<double, 2>>& q, bool closed, std::uint32_t pw, std::uint32_t ph) {
  const auto hit = v.vr->pick(doc_, v.cam, int(q[0][0]), int(q[0][1]), 0, render::PickFirst::Faces);
  const bool on = hit.face > 0;
  const Plane cp = v.cam.cplane();
  std::vector<Vec3> p;
  for (auto& s : q) {
    const render::Ray ray = v.cam.rayAt(s[0], s[1], pw, ph);
    std::optional<Vec3> at;
    if (on) at = hitObject(cache_, ray, hit.id);
    else if (const double d = ray.dir.dot(cp.normal()); std::abs(d) > 1e-9) at = ray.origin + ray.dir * ((cp.origin - ray.origin).dot(cp.normal()) / d);
    if (at && (p.empty() || (*at - p.back()).length() > 1e-6)) p.push_back(*at);
  }
  if (p.size() < 3) return print("That was too short to make a curve");
  // The hand shakes: each point moves to the middle of its neighbours a few times.
  for (int k = 0; k < 4 && !on; ++k) {
    std::vector<Vec3> n = p;
    for (std::size_t i = 1; i + 1 < p.size(); ++i) n[i] = (p[i - 1] + p[i] * 2 + p[i + 1]) * 0.25;
    p = n;
  }
  const double step = v.cam.mmPerPixel(double(ph)) * 10;
  std::vector<Vec3> kept{p.front()};
  for (auto& x : p)
    if ((x - kept.back()).length() > step) kept.push_back(x);
  if (!closed && (p.back() - kept.back()).length() > step * 0.2) kept.push_back(p.back());
  if (closed && kept.size() > 3 && (kept.back() - kept.front()).length() < step) kept.pop_back();
  try {
    TopoDS_Shape s = geom::interpCurve(kept.size() > 2 ? kept : p, closed).shape;
    if (!on && !closed) try {
        s = mdl::fitCrv(s, 3, step * 0.1);
      } catch (const std::exception&) {
      }
    if (on) try {
        s = srf::pull({s}, doc_.get(hit.id)->shape).at(0);
      } catch (const std::exception&) {
      }
    Object o;
    o.shape = s, o.layer = doc_.state().currentLayer;
    doc_.begin("Sketch");
    const ObjectId id = doc_.add(o);
    doc_.commit();
    doc_.setLastCreated({id});
    print("Drew a curve");
  } catch (const std::exception& e) {
    print(std::string("Sketch: ") + e.what());
  }
}

// ---------------------------------------------------------------- pictures of a view
std::vector<std::uint8_t> App::pictureOf(ViewPanel& v, double scaleBy, int& pw, int& ph) {
  scaleBy = std::clamp(scaleBy, 0.25, 4.0);
  const float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
  pw = std::max(16, int(v.size.x * dpi * scaleBy)), ph = std::max(16, int(v.size.y * dpi * scaleBy));
  render::ViewportRenderer vr(gpu_, cache_);
  vr.resize(std::uint32_t(pw), std::uint32_t(ph));
  render::DisplayOptions o = v.opt;
  o.showHidden = false;
  std::vector<render::OverlayLine> overlay = curvatureOverlay();
  for (auto& l : directionOverlay(v)) overlay.push_back(l);
  vr.render(doc_, v.cam, o, overlay);
  return vr.readPixels();
}

// ---------------------------------------------------------------- files
bool App::saveCopy(const fs::path& path) {
  Document d;
  d.editState("Copy", [&](Document::State& s) { s = doc_.state(); });
  if (!graph_.nodes().empty()) d.setNote("akriti.graph", graph_.toJson());
  std::error_code ec;
  if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
  fs::path part = path;
  part += ".part";
  io::saveAkr(d, part.string());
  fs::rename(part, path, ec);
  if (ec) fs::remove(path, ec), fs::rename(part, path, ec);
  return !ec;
}
fs::path App::autosavePath() const {
  return autosaveFolder() / ((currentPath_.empty() ? std::string("Untitled") : fs::path(currentPath_).stem().string()) + ".akr");
}
// Every frame: keep a copy while there is unsaved work, and take it away once it is saved.
void App::autosave() {
  const double now = ImGui::GetTime();
  if (!unsaved()) {
    if (autosaved_) {
      std::error_code ec;
      fs::remove(autosaved_->first, ec);
      autosaved_.reset();
    }
    autosaveAt_ = now;
    return;
  }
  if (autosaveMinutes_ <= 0 || scripted_ || now - autosaveAt_ < autosaveMinutes_ * 60 || ImGui::IsAnyMouseDown() || doc_.inTransaction()) return;
  autosaveAt_ = now;
  if (autosaved_ && autosaved_->second == doc_.changeCounter()) return;
  try {
    const fs::path p = autosavePath();
    if (saveCopy(p)) autosaved_ = {p, doc_.changeCounter()};
  } catch (const std::exception& e) {
    print(std::string("Autosave: ") + e.what());
  }
}

void App::startUpNotes() {
  std::error_code ec;
  int n = 0;
  for (auto& f : fs::directory_iterator(autosaveFolder(), ec)) n += f.path().extension() == ".akr";
  if (n) print("Akriti kept " + std::to_string(n) + (n == 1 ? " file" : " files") + " that had not been saved when it closed. Type Autosave Recover to open the newest.");
}

// ---------------------------------------------------------------- the commands
bool App::moreCommand(const std::string& line) {
  std::vector<std::string> w;
  {
    std::stringstream ss(line);
    for (std::string t; ss >> t;) w.push_back(t);
  }
  if (w.empty()) return false;
  const std::string h = low(w[0]), a = w.size() > 1 ? low(w[1]) : "";
  const std::string rest = w.size() > 1 ? line.substr(line.find(w[1], w[0].size())) : "";
  auto after2 = [&] { return w.size() > 2 ? line.substr(line.find(w[2], line.find(w[1], w[0].size()) + w[1].size())) : std::string(); };
  auto number = [&](std::size_t i, double def) {
    if (i >= w.size()) return def;
    char* e = nullptr;
    const double d = std::strtod(w[i].c_str(), &e);
    return e && *e == 0 ? d : def;
  };
  auto flip = [&](bool& f, const std::string& what) {
    f = a == "on" || a == "yes" ? true : a == "off" || a == "no" ? false : !f;
    print(what + (f ? " on" : " off"));
    savePrefs();
    return true;
  };
  ViewPanel& v = views_[activeView_];
  const double aspect = v.size.y > 1 ? double(v.size.x) / v.size.y : 1.5;
  auto say = [&](const std::string& s) { return print(s), true; };
  auto fail = [&](const std::exception& e) { return print(w[0] + ": " + e.what()), true; };
  if (shapeCommand(line)) return true;

  // ---- control points
  if (h == "ptoffselected" || h == "hidept" || h == "showpt" || h == "invertpt" || h == "selconnected" || h == "selcontrolpointregion") {
    if (h == "ptoffselected") {
      std::set<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
      for (auto& [id, k] : cpSel_) ids.insert(id);
      if (ids.empty()) return say("Select the objects whose points to hide, or pick some of their points");
      for (auto id : ids) pointsOn_.erase(id), editPoints_.erase(id);
      std::erase_if(cpSel_, [&](auto& p) { return ids.count(p.first) > 0; });
      return true;
    }
    if (h == "showpt") return hiddenPoints_.clear(), say("Every control point shows");
    if (h == "hidept") {
      if (cpSel_.empty()) return say("Pick control points first (PointsOn shows them)");
      hiddenPoints_.insert(cpSel_.begin(), cpSel_.end());
      const auto n = cpSel_.size();
      cpSel_.clear();
      return say(std::to_string(n) + " hidden. ShowPt shows them again.");
    }
    if (pointsOn_.empty()) return say("No control points are on (PointsOn shows them)");
    std::set<std::pair<ObjectId, int>> out;
    for (auto id : pointsOn_) {
      auto* n = controlNet(id);
      if (!n) continue;
      const int nu = n->uCount ? n->uCount : int(n->points.size()), nv = n->uCount ? n->vCount : 1;
      int i0 = nu, i1 = -1, j0 = nv, j1 = -1;
      for (int k = 0; k < nu * nv; ++k)
        if (cpSel_.count({id, k})) i0 = std::min(i0, k / nv), i1 = std::max(i1, k / nv), j0 = std::min(j0, k % nv), j1 = std::max(j1, k % nv);
      for (int k = 0; k < nu * nv; ++k) {
        if (hiddenPoints_.count({id, k})) continue;
        const bool was = cpSel_.count({id, k}) > 0;
        bool now = was;
        if (h == "invertpt") now = !was;
        else if (h == "selcontrolpointregion") now = i1 >= 0 && k / nv >= i0 && k / nv <= i1 && k % nv >= j0 && k % nv <= j1;
        else
          for (auto [di, dj] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            int i = k / nv + di, j = k % nv + dj;
            if (n->closedU) i = (i + nu) % nu;
            if (n->closedV) j = (j + nv) % nv;
            now |= i >= 0 && i < nu && j >= 0 && j < nv && cpSel_.count({id, i * nv + j});
          }
        if (now) out.insert({id, k});
      }
    }
    if (cpSel_.empty() && h != "invertpt") return say("Pick control points first");
    cpSel_ = out;
    return say(std::to_string(cpSel_.size()) + " control points picked");
  }

  // ---- saved selections
  if (h == "namedselections" || h == "namedselection") {
    const std::string name = after2();
    if (a.empty()) return showSelections_ = true, true;
    auto& notes = doc_.state().notes;
    if (a == "list") {
      std::string s;
      for (auto& [k, val] : notes)
        if (k.rfind("sel:", 0) == 0) s += (s.empty() ? "" : ", ") + k.substr(4);
      return say(s.empty() ? "No saved selections" : "Saved selections: " + s);
    }
    if (name.empty()) return say("NamedSelections Save, Restore or Delete <name>, or List");
    if (a == "save") {
      if (doc_.selection().empty()) return say("Select objects first");
      doc_.setNote("sel:" + name, idList(doc_.selection()));
      return say("Saved the selection " + name + " (it is kept in the file)");
    }
    auto it = notes.find("sel:" + name);
    if (it == notes.end()) return say("No selection called " + name);
    if (a == "delete") return doc_.removeNote("sel:" + name), true;
    if (a != "restore") return say("NamedSelections Save, Restore or Delete <name>, or List");
    std::vector<ObjectId> ids;
    std::stringstream ss(it->second);
    for (std::string t; std::getline(ss, t, ',');)
      if (auto o = doc_.get(ObjectId(std::strtoull(t.c_str(), nullptr, 10))); o && doc_.isSelectable(*o)) ids.push_back(o->id);
    doc_.selectOnly(ids);
    return say(std::to_string(ids.size()) + " objects selected");
  }

  // ---- views
  if (h == "dollyzoom") {
    const double lens = number(1, 0);
    if (!v.cam.perspective()) return say("DollyZoom works in a perspective view");
    if (lens <= 0) return say("DollyZoom <lens length in mm>: what is at the target keeps its size");
    saveView(v);
    const double was = std::tan(v.cam.fovYDeg * kPi / 360), now = 12.0 / lens;
    v.cam.fovYDeg = std::clamp(2 * std::atan(now) * 180 / kPi, 1.0, 150.0);
    v.cam.distance *= was / std::tan(v.cam.fovYDeg * kPi / 360);
    return true;
  }
  if (h == "nextorthoviewport" || h == "nextperspectiveviewport") {
    for (int k = 1; k <= 4; ++k) {
      const int i = (activeView_ + k) % 4;
      if (views_[i].cam.perspective() != (h == "nextperspectiveviewport")) continue;
      activeView_ = i;
      if (maximized_ >= 0) maximized_ = i;
      return say("Active view: " + views_[i].title);
    }
    return say("There is no such view");
  }
  if (h == "zoomends") {
    std::vector<Vec3> ends;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Curve && !o->annotation) {
        Vec3 s, e, ts, te;
        mdl::curveEnds(o->shape, s, e, ts, te);
        if ((s - e).length() > 1e-6) ends.push_back(s), ends.push_back(e);
      }
    if (ends.empty()) return say("Select open curves first; ZoomEnds goes to one end after another");
    static std::size_t next = 0;
    saveView(v);
    v.cam.target = ends[next % ends.size()];
    const double r = std::max(doc_.boundingBox().diagonal() / 60, 1e-3);
    if (v.cam.perspective()) v.cam.distance = r * 3;
    else v.cam.orthoHeight = r;
    print("End " + std::to_string(next % ends.size() + 1) + " of " + std::to_string(ends.size()));
    return ++next, true;
  }
  if (h == "setzoomextentsborder") {
    const double d = number(1, 0);
    if (d < 0.5 || d > 5) return say("SetZoomExtentsBorder <0.5 to 5>: 1.1 leaves a tenth free round the model");
    render::Camera::extentsBorder = d;
    savePrefs();
    return true;
  }
  if (h == "orientcameratosrf" || h == "viewclippingsections") {
    std::optional<Plane> pl;
    for (auto id : doc_.objectIds()) {
      auto o = doc_.get(id);
      const bool sel = doc_.selection().count(id) > 0;
      if (h == "viewclippingsections") {
        if (!clip::isClippingPlane(*o) || (!sel && pl)) continue;
        pl = sections::frameOf(clip::planeOf(*o));
      } else if (sel && !pl && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid)) {
        const auto f = srf::frameAt(o->shape, geom::centroid(o->shape));
        Plane q;
        q.origin = f.origin;
        q.xAxis = std::abs(f.normal.z) < 0.99 ? Vec3{0, 0, 1}.cross(f.normal).normalized() : Vec3{1, 0, 0};
        q.xAxis = (q.xAxis - f.normal * q.xAxis.dot(f.normal)).normalized();
        q.yAxis = f.normal.cross(q.xAxis);
        pl = q;
      }
    }
    if (!pl) return say(h == "viewclippingsections" ? "There is no clipping plane" : "Select a surface first");
    saveView(v);
    v.cam.customCPlane = *pl;
    viewCommand("Plan");
    v.cam.target = pl->origin;
    v.fitPending = h == "viewclippingsections";
    return true;
  }
  if (h == "copycplanesettingstoall") {
    for (auto& x : views_) x.opt.grid = v.opt.grid, x.opt.axes = v.opt.axes;
    return say("Every view shows the grid as this one does");
  }
  if (h == "highlightobjectlayers") {
    std::set<LayerId> l;
    for (auto id : doc_.selection()) l.insert(doc_.get(id)->layer);
    if (l.empty()) return say("Select objects first");
    std::string s;
    for (auto id : l) s += (s.empty() ? "" : ", ") + doc_.layerPath(id);
    windowCommand("Layer", false);
    return say("On " + s);
  }

  // ---- switches
  if (h == "projectosnap") return flip(snaps_.project, "Snaps projected onto the construction plane");
  if (h == "snaptolocked") return flip(snapLocked_, "Snapping to locked objects");
  if (h == "showosnap") return flip(snapBar_, "Object snap bar");
  if (h == "viewporttabs") return flip(viewTabs_, "Viewport tabs");
  if (h == "setplanar") return flip(snaps_.planar, "Planar");
  if (h == "selectionfilternone") {
    selFilter_ = SelectionFilter{};
    selFilter_.points = selFilter_.curves = selFilter_.surfaces = selFilter_.polysurfaces = selFilter_.meshes = selFilter_.annotations = false;
    applyFilterChange();
    return say("The selection filter lets nothing through; SelectionFilterToggle turns it off");
  }
  if (h == "gumballreset") return gumball_.placedFor.clear(), say("The gumball is back on its objects");
  if (h == "gumballrelocate") return say("Hold Ctrl and drag the gumball to where you want it; GumballReset puts it back");

  // ---- windows
  if (h == "options" || h == "optionspage" || h == "gumballsettings") return showOptions_ = true, optionsPage_ = h == "gumballsettings" ? 1 : optionsPage_, true;
  if (h == "documentproperties" || h == "documentpropertiespage") return showOptions_ = true, optionsPage_ = 0, true;
  if (h == "propertiespage") return windowCommand("Properties", false), true;
  if (h == "displayproperties") return rightBar_ = true, showSideTab_ = 2, true;
  if (h == "documenttext" || h == "notes") return (h == "notes" ? showNotes_ : showDocText_) = true, true;
  if (h == "macroeditor" || h == "macros") return showMacros_ = true, true;
  if (h == "popupmenu") return radialOpen_ = true, radialCenter_ = ImGui::GetIO().MousePos, true;
  if (h == "popuppopular") return popupPopular_ = true, true;
  if (h == "toolbar" || h == "showtoolbar") {
    if (rest.empty()) return say("ShowToolbar <name>, such as Curve Tools");
    if (!showToolbarTab(rest)) return say("No toolbar called " + rest);
    return true;
  }
  if (h == "minimize") return glfwIconifyWindow(window_), true;
  if (h == "restore") return glfwRestoreWindow(window_), true;
#if AKRITI_HAVE_PYTHON
  if (h == "editpythonscript" || h == "scripteditor" || h == "editscript") return rightBar_ = true, showSideTab_ = 5, true;
  if (h == "runpythonscript") {
    std::string p = rest.empty() ? openFileDialog("Run a Python script", {{"Python", {"py"}}}) : rest;
    if (p.empty()) return rest.empty() && !nativeDialogsAvailable() ? say("RunPythonScript <file>") : true;
    std::ifstream in(p, std::ios::binary);
    if (!in) return say("Could not read " + p);
    std::stringstream code;
    code << in.rdbuf();
    if (!python_) python_ = std::make_unique<py::ScriptHost>(doc_);
    auto r = python_->runString(code.str());
    std::stringstream out(r.output);
    for (std::string l; std::getline(out, l);) print(l);
    if (!r.ok) print("Python error: " + r.error.substr(0, r.error.find('\n')));
    return true;
  }
#endif

  // ---- files
  try {
    if (h == "saveacopy") {
      std::string p = rest.empty() ? saveFileDialog("Save a copy", {{"Akriti", {"akr"}}}, "copy.akr") : rest;
      if (p.empty()) return rest.empty() && !nativeDialogsAvailable() ? say("SaveACopy <file>") : true;
      if (low(fs::path(p).extension().string()) != ".akr") p += ".akr";
      return say(saveCopy(p) ? "Saved a copy as " + fs::path(p).filename().string() + "; you go on in the file you had" : "Could not write " + p);
    }
    if (h == "savesmall") return saveDocument(false), true;   // pictures of shapes are never kept, so files are small already
    if (h == "incrementalsave") {
      if (currentPath_.empty()) return say("Save the file once first");
      fs::path p = currentPath_;
      std::string stem = p.stem().string();
      std::size_t d = stem.size();
      while (d > 0 && std::isdigit((unsigned char)stem[d - 1])) --d;
      const std::string digits = stem.substr(d);
      std::string base = digits.empty() ? stem + " " : stem.substr(0, d);
      for (long n = digits.empty() ? 1 : std::atol(digits.c_str()) + 1; n < 1000000; ++n) {
        std::string num = std::to_string(n);
        num.insert(0, std::max<std::size_t>(digits.empty() ? 3 : digits.size(), num.size()) - num.size(), '0');
        const fs::path q = p.parent_path() / (base + num + ".akr");
        if (fs::exists(q)) continue;
        if (!graph_.nodes().empty()) doc_.setNote("akriti.graph", graph_.toJson());
        io::saveAkr(doc_, q.string());
        currentPath_ = q.string();
        markSaved();
        return say("Saved " + q.filename().string());
      }
      return true;
    }
    if (h == "saveastemplate") {
      const std::string n = rest.empty() ? "Default" : rest;
      if (n.find_first_of("/\\:*?\"<>|") != std::string::npos) return say("Use a plain name");
      return say(saveCopy(templateFolder() / (n + ".akr")) ? n == "Default" ? "New files now start as this one" : "Saved the template " + n + "; New " + n + " starts from it" : "Could not write the template");
    }
    if (h == "new" && !rest.empty()) {
      const fs::path t = templateFolder() / (rest + ".akr");
      if (!fs::exists(t)) return say("No template called " + rest);
      askThen([this, t] { startNew(), startFrom(t); });
      return true;
    }
    if (h == "revert") {
      if (currentPath_.empty()) return say("This file was never saved");
      const std::string p = currentPath_;
      askThen([this, p] { loadFile(p, true); });
      return true;
    }
    if (h == "autosave") {
      if (a == "recover") {
        fs::path best;
        fs::file_time_type t{};
        std::error_code ec;
        for (auto& f : fs::directory_iterator(autosaveFolder(), ec))
          if (f.path().extension() == ".akr" && (best.empty() || f.last_write_time() > t)) best = f.path(), t = f.last_write_time();
        if (best.empty()) return say("Nothing was kept");
        askThen([this, best] {
          loadFile(best.string(), true);
          std::error_code e;
          fs::remove(best, e);
          currentPath_.clear();   // it has no place of its own yet
          savedChange_ = ~std::uint64_t(0);
          print("This is the copy Akriti kept. Save it under a name.");
        });
        return true;
      }
      if (a == "off" || a == "no") autosaveMinutes_ = 0;
      else if (const double m = number(1, -1); m > 0) autosaveMinutes_ = m;
      else return say(saveCopy(autosavePath()) ? "Kept a copy" : "Could not write the copy");
      savePrefs();
      return say(autosaveMinutes_ > 0 ? "Unsaved work is kept every " + w[1] + " minutes" : "Autosave is off");
    }
    if (h == "setworkingfolder") {
      if (rest.empty()) return say("Working folder: " + fs::current_path().string());
      fs::current_path(rest);
      return say("Working folder: " + fs::current_path().string());
    }
    if (h == "optionsexport" || h == "optionsimport") {
      const bool out = h == "optionsexport";
      std::string p = !rest.empty() ? rest : out ? saveFileDialog("Export options", {{"Akriti options", {"txt"}}}, "akriti-options.txt") : openFileDialog("Import options", {{"Akriti options", {"txt"}}});
      if (p.empty()) return true;
      if (out) {
        std::ofstream f(p, std::ios::binary);
        for (auto& [k, val] : loadModelSettings()) f << k << "=" << val << "\n";
        return say(f.good() ? "Saved the options" : "Could not write " + p);
      }
      std::ifstream f(p, std::ios::binary);
      if (!f) return say("Could not read " + p);
      auto s = loadModelSettings();
      int n = 0;
      for (std::string l; std::getline(f, l);)
        if (const auto e = l.find('='); e != std::string::npos && e > 0) s[l.substr(0, e)] = l.substr(e + 1, l.find('\r') == std::string::npos ? std::string::npos : l.find('\r') - e - 1), ++n;
      if (!n) return say("There are no options in that file");
      saveModelSettings(s), keyOverrides_.clear(), shortcuts_.clear(), loadPrefs(), applyTheme(lightTheme_);
      return say("Took over " + std::to_string(n) + " options");
    }
    if (h == "readcommandfile") {
      std::string p = rest.empty() ? openFileDialog("Read commands", {{"Text", {"txt"}}}) : rest;
      if (p.empty()) return true;
      std::ifstream f(p, std::ios::binary);
      if (!f) return say("Could not read " + p);
      std::stringstream t;
      t << f.rdbuf();
      runLines(t.str());
      return true;
    }
    if (h == "viewcapturetoclipboard") {
      int pw = 0, ph = 0;
      const auto px = pictureOf(v, number(1, 1), pw, ph);
#ifdef _WIN32
      const std::size_t row = std::size_t(pw) * 4;
      HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + row * std::size_t(ph));
      if (!mem || px.size() < row * std::size_t(ph)) return say("Could not make the picture");
      auto* to = static_cast<std::uint8_t*>(GlobalLock(mem));
      BITMAPINFOHEADER bi{};
      bi.biSize = sizeof bi, bi.biWidth = pw, bi.biHeight = ph, bi.biPlanes = 1, bi.biBitCount = 32, bi.biCompression = BI_RGB;
      std::memcpy(to, &bi, sizeof bi);
      to += sizeof bi;
      for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
          const std::uint8_t* s = &px[(std::size_t(ph - 1 - y) * std::size_t(pw) + std::size_t(x)) * 4];
          std::uint8_t* d = to + (std::size_t(y) * std::size_t(pw) + std::size_t(x)) * 4;
          d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = 255;
        }
      GlobalUnlock(mem);
      if (!OpenClipboard(nullptr)) return GlobalFree(mem), say("Another program holds the clipboard; try again");
      EmptyClipboard();
      const bool ok = SetClipboardData(CF_DIB, mem) != nullptr;
      CloseClipboard();
      return say(ok ? "Copied a picture of " + v.title : "The clipboard did not take the picture");
#else
      return say(px.empty() ? "Could not make the picture" : "Pictures go to the clipboard on Windows; ViewCaptureToFile saves one here");
#endif
    }
  } catch (const std::exception& e) {
    return fail(e);
  }
  (void)aspect;
  return false;
}

void App::runLines(const std::string& text) {
  std::string all;
  std::stringstream ss(text);
  for (std::string l; std::getline(ss, l);) {
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
    while (!l.empty() && (l.front() == ' ' || l.front() == '!' || l.front() == '_' || l.front() == '\'')) l.erase(l.begin());
    if (!l.empty() && l[0] != '/') all += l + ";";
  }
  const bool was = scripted_;
  runCommands(all);
  scripted_ = was;
  for (auto& v : views_) v.fitPending = false;
}

// A new file that starts as a template.
void App::startFrom(const fs::path& t) {
  try {
    Document d;
    io::loadAkr(d, t.string());
    doc_ = std::move(d);
    auto g = doc_.state().notes.find("akriti.graph");
    graph_.fromJson(g != doc_.state().notes.end() ? g->second : "");
    markSaved();
    zoomExtentsAll();
  } catch (const std::exception& e) {
    print(std::string("The template could not be read: ") + e.what());
  }
}
void App::startTemplate() {
  std::error_code ec;
  if (const fs::path t = templateFolder() / "Default.akr"; !scripted_ && fs::exists(t, ec)) startFrom(t);
}

// ---------------------------------------------------------------- their windows
void App::moreWindows() {
  const float k = ImGui::GetFontSize() / 13.0f;
  const ImVec2 mid = ImGui::GetMainViewport()->GetCenter();
  if (showOptions_) {
    ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({520 * k, 440 * k}, ImGuiCond_Appearing);
    if (ImGui::Begin("Options", &showOptions_, ImGuiWindowFlags_NoCollapse)) {
      static const char* pages[] = {"This document", "Drawing aids", "View", "Files"};
      ImGui::BeginChild("pages", {130 * k, 0}, ImGuiChildFlags_Borders);
      for (int i = 0; i < 4; ++i)
        if (ImGui::Selectable(pages[i], optionsPage_ == i)) optionsPage_ = i;
      ImGui::Separator();
      if (ImGui::Selectable("Keys...")) showKeys_ = true;
      if (ImGui::Selectable("Annotation styles...")) showStyles_ = true;
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("page");
      ImGui::PushItemWidth(150 * k);
      bool changed = false;
      auto number = [&](const char* label, double& value, double lo, double hi) {
        double x = value;
        if (ImGui::InputDouble(label, &x, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue) || (ImGui::IsItemDeactivatedAfterEdit() && x != value)) {
          if (x >= lo && x <= hi) value = x, changed = true;
        }
      };
      if (optionsPage_ == 0) {
        ImGui::SeparatorText("Units and tolerance");
        const LengthUnit all[] = {LengthUnit::Millimetre, LengthUnit::Centimetre, LengthUnit::Metre, LengthUnit::Inch, LengthUnit::Foot};
        if (ImGui::BeginCombo("Units", unitName(doc_.state().units))) {
          for (auto u : all)
            if (ImGui::Selectable(unitName(u), u == doc_.state().units)) doc_.setUnits(u);
          ImGui::EndCombo();
        }
        auto state = [&](const char* label, const char* undo, double Document::State::*field, double lo, double hi) {
          double x = doc_.state().*field;
          const double was = x;
          number(label, x, lo, hi);
          if (x != was) doc_.editState(undo, [&](Document::State& s) { s.*field = x; });
        };
        state("Absolute tolerance (mm)", "Tolerance", &Document::State::absoluteTolerance, 1e-6, 10);
        ImGui::SeparatorText("Lines and hatches");
        state("Linetype scale", "Linetype scale", &Document::State::linetypeScale, 1e-6, 1e6);
        state("Hatch scale", "Hatch scale", &Document::State::hatchScale, 1e-6, 1e6);
        state("Default print width (mm)", "Print width", &Document::State::defaultPrintWidth, 0.01, 10);
        changed = false;
        ImGui::SeparatorText("About this file");
        ImGui::TextWrapped("%s", doc_.summary().c_str());
        if (ImGui::Button("Notes...")) showNotes_ = true;
        ImGui::SameLine();
        if (ImGui::Button("User text...")) showDocText_ = true;
      } else if (optionsPage_ == 1) {
        ImGui::SeparatorText("Snaps");
        changed |= ImGui::Checkbox("Object snaps", &snaps_.osnap);
        changed |= ImGui::Checkbox("Project snaps onto the construction plane", &snaps_.project);
        changed |= ImGui::Checkbox("Snap to locked objects", &snapLocked_);
        changed |= ImGui::Checkbox("Snap to points behind surfaces", &snapOccluded_);
        number("Reach of snaps (pixels)", snaps_.radiusPx, 2, 100);
        changed |= ImGui::Checkbox("Grid snap", &snaps_.grid);
        number("Grid snap spacing (mm)", snaps_.gridStep, 1e-6, 1e6);
        ImGui::SeparatorText("Ortho and tracking");
        changed |= ImGui::Checkbox("Ortho", &snaps_.ortho);
        number("Ortho angle (degrees)", snaps_.orthoAngle, 1, 180);
        changed |= ImGui::Checkbox("Planar", &snaps_.planar);
        ImGui::SeparatorText("Moving things");
        number("Alt+arrows move by (mm)", nudgeStep_[0], 1e-6, 1e6);
        number("With Ctrl", nudgeStep_[1], 1e-6, 1e6);
        number("With Shift", nudgeStep_[2], 1e-6, 1e6);
        changed |= ImGui::Checkbox("Gumball", &gumballOn_);
        bool world = gumballAlign_ == GumballAlign::World;
        if (ImGui::Checkbox("The gumball follows the world axes", &world)) gumballAlign_ = world ? GumballAlign::World : GumballAlign::CPlane, changed = true;
      } else if (optionsPage_ == 2) {
        if (ImGui::Checkbox("Light theme", &lightTheme_)) applyTheme(lightTheme_), changed = true;
        changed |= ImGui::Checkbox("Crosshair across the view", &crosshair_);
        changed |= ImGui::Checkbox("Show linetypes", &linetypeDisplay_);
        changed |= ImGui::Checkbox("Status bar shows world coordinates", &worldCoords_);
        changed |= ImGui::Checkbox("Object snap bar", &snapBar_);
        changed |= ImGui::Checkbox("Viewport tabs", &viewTabs_);
        number("Zoom Extents border", render::Camera::extentsBorder, 0.5, 5);
        ImGui::TextDisabled("1.1 leaves a tenth free round the model");
      } else {
        number("Keep unsaved work every (minutes)", autosaveMinutes_, 0, 1000);
        ImGui::TextWrapped("0 turns it off. If Akriti closes by accident, Autosave Recover opens the copy.");
        if (ImGui::Button("New files start as this one")) moreCommand("SaveAsTemplate");
        std::error_code ec;
        if (const fs::path t = templateFolder() / "Default.akr"; fs::exists(t, ec)) {
          ImGui::SameLine();
          if (ImGui::Button("Start empty again")) fs::remove(t, ec);
        }
        ImGui::Separator();
        if (ImGui::Button("Export options...")) moreCommand("OptionsExport");
        ImGui::SameLine();
        if (ImGui::Button("Import options...")) moreCommand("OptionsImport");
      }
      if (changed) savePrefs();
      ImGui::PopItemWidth();
      ImGui::EndChild();
    }
    ImGui::End();
  }
  if (showNotes_) {
    ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({420 * k, 320 * k}, ImGuiCond_Appearing);
    if (ImGui::Begin("Notes", &showNotes_, ImGuiWindowFlags_NoCollapse)) {
      static std::string text;
      static bool editing = false;
      if (!editing) {
        auto it = doc_.state().notes.find("notes");
        text = it == doc_.state().notes.end() ? "" : it->second;
      }
      ImGui::InputTextMultiline("##notes", &text, {-1, -1});
      editing = ImGui::IsItemActive();
      if (ImGui::IsItemDeactivatedAfterEdit()) text.empty() ? doc_.removeNote("notes") : doc_.setNote("notes", text);
    }
    ImGui::End();
  }
  if (showDocText_) {
    ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({460 * k, 320 * k}, ImGuiCond_Appearing);
    if (ImGui::Begin("Document user text", &showDocText_, ImGuiWindowFlags_NoCollapse)) {
      static std::string key, value;
      ImGui::SetNextItemWidth(130 * k);
      ImGui::InputTextWithHint("##k", "Key", &key);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(200 * k);
      ImGui::InputTextWithHint("##v", "Value", &value);
      ImGui::SameLine();
      if (ImGui::Button("Set") && !key.empty()) doc_.setNote("text:" + key, value), key.clear(), value.clear();
      std::string gone;
      if (ImGui::BeginTable("t", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        for (auto& [n, t] : doc_.state().notes) {
          if (n.rfind("text:", 0) != 0) continue;
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          if (ImGui::Selectable(n.substr(5).c_str())) key = n.substr(5), value = t;
          ImGui::TableNextColumn();
          ImGui::TextWrapped("%s", t.c_str());
          ImGui::TableNextColumn();
          ImGui::PushID(n.c_str());
          if (ImGui::SmallButton("Delete")) gone = n;
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      if (!gone.empty()) doc_.removeNote(gone);
    }
    ImGui::End();
  }
  if (showMacros_) {
    ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({460 * k, 340 * k}, ImGuiCond_Appearing);
    if (ImGui::Begin("Macros", &showMacros_, ImGuiWindowFlags_NoCollapse)) {
      ImGui::TextWrapped("One command on each line, as you would type it.");
      static std::string name = "Macro";
      if (ImGui::BeginCombo("##m", name.c_str())) {
        for (auto& [n, t] : macros_)
          if (ImGui::Selectable(n.c_str(), n == name)) name = n, macroText_ = t;
        ImGui::EndCombo();
      }
      ImGui::SetNextItemWidth(160 * k);
      ImGui::InputText("Name", &name);
      ImGui::SameLine();
      if (ImGui::Button("Keep") && !name.empty() && name.find('=') == std::string::npos) macros_[name] = macroText_, savePrefs();
      ImGui::SameLine();
      if (ImGui::Button("Delete") && macros_.erase(name)) savePrefs();
      ImGui::InputTextMultiline("##text", &macroText_, {-1, -ImGui::GetFrameHeightWithSpacing()});
      if (ImGui::Button("Run", {-1, 0})) runLines(macroText_);
    }
    ImGui::End();
  }
  if (showSelections_) {
    ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({300 * k, 280 * k}, ImGuiCond_Appearing);
    if (ImGui::Begin("Saved selections", &showSelections_, ImGuiWindowFlags_NoCollapse)) {
      static std::string name;
      ImGui::SetNextItemWidth(170 * k);
      ImGui::InputTextWithHint("##n", "Name", &name);
      ImGui::SameLine();
      ImGui::BeginDisabled(name.empty() || doc_.selection().empty());
      if (ImGui::Button("Save")) moreCommand("NamedSelections Save " + name), name.clear();
      ImGui::EndDisabled();
      std::string run;
      for (auto& [n, t] : doc_.state().notes) {
        if (n.rfind("sel:", 0) != 0) continue;
        ImGui::PushID(n.c_str());
        if (ImGui::Selectable(n.substr(4).c_str(), false, 0, {ImGui::GetContentRegionAvail().x - 60 * k, 0})) run = "NamedSelections Restore " + n.substr(4);
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) run = "NamedSelections Delete " + n.substr(4);
        ImGui::PopID();
      }
      if (!run.empty()) moreCommand(run);
    }
    ImGui::End();
  }
  if (popupPopular_) ImGui::OpenPopup("popular"), popupPopular_ = false;
  if (ImGui::BeginPopup("popular")) {
    std::map<std::string, int> n;
    for (auto& l : history_)
      if (const std::string c = l.substr(0, l.find(' ')); !c.empty() && low(c) != "popuppopular" && c[0] != '#' && (CommandRegistry::instance().find(c) || findAppCommand(c))) ++n[c];
    std::vector<std::pair<int, std::string>> v;
    for (auto& [c, k2] : n) v.push_back({-k2, c});
    std::sort(v.begin(), v.end());
    if (v.empty()) ImGui::TextDisabled("The commands you use most will be here");
    for (std::size_t i = 0; i < v.size() && i < 15; ++i)
      if (ImGui::MenuItem(v[i].second.c_str())) startCommand(v[i].second);
    ImGui::EndPopup();
  }
}

}  // namespace ak::app
