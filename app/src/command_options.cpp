// Options at a command's prompt, as buttons beside the command line and, for commands with
// many, in a window; and the live preview of what the command will do at the cursor.
#include "app.hpp"

#include <akriti/trace.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace ak::app {

void selectWholeOnDoubleClick() {
  if (!ImGui::IsItemActive() || !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) return;
  if (auto* t = ImGui::GetInputTextState(ImGui::GetItemID())) t->SelectAll();
}

// What the running command may ask about the view it is in.
void App::tellView(const ViewPanel& v) {
  ViewInfo i;
  i.name = v.title;
  if (std::size_t at = std::size_t(&v - views_.data()); modelView(int(at))) i.pane = int(at);
  i.screen = Plane{v.cam.target, v.cam.right(), v.cam.up()};
  i.perspective = v.cam.perspective();
  i.eye = v.cam.eye();
  i.lens = (v.cam.eye() - v.cam.target).length();
  double ph = std::max(1.0f, v.size.y);
  double mm = v.cam.mmPerPixel(ph);
  i.width = v.size.x * mm;
  i.height = v.size.y * mm;
  if (gumballOn_ && (!doc_.selection().empty() || gumballOnParts()) && gumball_.active < 0) {
    gumballPlace(v);
    if (gumball_.box.valid()) i.gumball = Plane{gumball_.centre, gumball_.axes[0], gumball_.axes[1]};
  }
  session_.view = i;
}

// The point of a curve nearest the mouse on screen, or where the mouse meets a surface.
std::optional<Vec3> App::nearestOnShape(const ViewPanel& v, const TopoDS_Shape& s, double mx, double my,
                                        std::uint32_t pw, std::uint32_t ph) const {
  static const void* kept = nullptr;
  static TopoDS_Shape keptShape;
  static DisplayMesh mesh;
  if (kept != s.TShape().get() || !keptShape.IsPartner(s) || !(keptShape.Location() == s.Location())) {
    kept = s.TShape().get();
    keptShape = s;
    mesh = tessellate(s);
  }
  if (!mesh.indices.empty()) {
    render::Ray r = v.cam.rayAt(mx, my, pw, ph);
    double best = 1e300;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
      Vec3 p[3];
      for (int k = 0; k < 3; ++k) {
        const float* q = &mesh.positions[3 * mesh.indices[t + k]];
        p[k] = mesh.origin + Vec3{q[0], q[1], q[2]};
      }
      Vec3 e1 = p[1] - p[0], e2 = p[2] - p[0], h = r.dir.cross(e2);
      double a = e1.dot(h);
      if (std::abs(a) < 1e-14) continue;
      Vec3 w = r.origin - p[0];
      double u = w.dot(h) / a;
      Vec3 q = w.cross(e1);
      double vv = r.dir.dot(q) / a, d = e2.dot(q) / a;
      if (u >= 0 && vv >= 0 && u + vv <= 1 && (v.cam.perspective() ? d > 0 : true) && d < best) best = d;
    }
    if (best < 1e299) return r.origin + r.dir * best;
    return std::nullopt;
  }
  double best = 1e300;
  std::optional<Vec3> at;
  for (auto& pl : mesh.edgePolylines)
    for (std::size_t i = 1; i < pl.size(); ++i) {
      double ax, ay, bx, by;
      if (!v.cam.project(pl[i - 1], pw, ph, ax, ay) || !v.cam.project(pl[i], pw, ph, bx, by)) continue;
      double dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
      double t = l > 0 ? std::clamp(((mx - ax) * dx + (my - ay) * dy) / l, 0.0, 1.0) : 0;
      double d = std::hypot(ax + dx * t - mx, ay + dy * t - my);
      if (d < best) best = d, at = pl[i - 1] + (pl[i] - pl[i - 1]) * t;
    }
  return at;
}

// ---- options ----------------------------------------------------------------------------------

namespace {
std::string shown(const OptionSpec& o) {
  if (o.kind == OptionSpec::Action) return o.name;
  std::string v = o.value;
  if (v.size() > 24) v = v.substr(0, 22) + "..";
  return o.name + "=" + v;
}
}  // namespace

// The prompt without the list of choices: those are buttons beside it.
std::string App::promptText() const {
  std::string p = session_.prompt();
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Choice || in->choices.empty()) return p;
  std::string list = " (";
  for (std::size_t i = 0; i < in->choices.size(); ++i) list += (i ? "/" : "") + in->choices[i];
  if (auto at = p.find(list + ")"); at != std::string::npos) p.erase(at, list.size() + 1);
  return p;
}

bool App::optionRow() {
  if (asking_ || session_.status() != CommandSession::Status::Collecting) return false;
  auto* in = session_.currentInput();
  if (!in) return false;
  struct Item {
    std::string label;
    bool lit;
    const OptionSpec* option;  // null for a choice
  };
  std::vector<Item> items;
  const auto options = session_.options();
  if (!in->window)  // otherwise a window shows them
    for (auto& o : options) items.push_back({shown(o), o.kind == OptionSpec::Toggle && o.value == o.values.back(), &o});
  if (in->kind == InputKind::Choice && !in->window)
    for (auto& ch : in->choices) items.push_back({ch, ch == in->defaultValue, nullptr});
  if (items.empty()) return false;
  const std::vector<int> letters = !in->window ? optionLetters(options) : std::vector<int>{};

  std::string press, choose;
  std::pair<std::string, std::string> set;
  auto values = [&](const OptionSpec& o) {
    for (auto& v : o.values)
      if (ImGui::MenuItem(v.c_str(), nullptr, v == o.value)) set = {o.name, v};
  };
  // Keep room for typing: what doesn't fit goes under "More".
  const float gap = ImGui::GetStyle().ItemSpacing.x, pad = 2 * ImGui::GetStyle().FramePadding.x;
  float room = ImGui::GetContentRegionAvail().x - 260 * uiPx();
  std::size_t n = 0;
  for (; n < items.size(); ++n) {
    auto& it = items[n];
    float w = ImGui::CalcTextSize(it.label.c_str()).x + pad + gap;
    if (w > room) break;
    room -= w;
    ImGui::PushID(int(n));
    if (it.lit) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    const bool clicked = ImGui::SmallButton(it.label.c_str());
    if (it.option && letters[n] >= 0) {  // the letter that picks it, typed alone
      const std::size_t k = std::size_t(letters[n]);
      if (k < it.label.size()) {
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        const char* text = it.label.c_str();
        const float x = lo.x + ImGui::GetStyle().FramePadding.x + ImGui::CalcTextSize(text, text + k).x;
        ImGui::GetWindowDrawList()->AddLine({x, hi.y - 2}, {x + ImGui::CalcTextSize(text + k, text + k + 1).x, hi.y - 2}, ImGui::GetColorU32(ImGuiCol_Text));
      }
    }
    if (it.lit) ImGui::PopStyleColor();
    if (clicked) {
      if (!it.option) choose = it.label;
      else if (it.option->kind == OptionSpec::List) ImGui::OpenPopup("values");
      else press = it.option->name;
    }
    if (it.option && ImGui::BeginPopup("values")) {
      values(*it.option);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::SameLine();
  }
  if (n < items.size()) {
    if (ImGui::SmallButton("More...")) ImGui::OpenPopup("more options");
    if (ImGui::BeginPopup("more options")) {
      for (; n < items.size(); ++n) {
        auto& it = items[n];
        if (!it.option) {
          if (ImGui::MenuItem(it.label.c_str(), nullptr, it.lit)) choose = it.label;
        } else if (it.option->kind == OptionSpec::List) {
          if (ImGui::BeginMenu(it.label.c_str())) {
            values(*it.option);
            ImGui::EndMenu();
          }
        } else if (ImGui::MenuItem(it.label.c_str())) {
          press = it.option->name;
        }
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine();
  }
  if (!choose.empty()) {
    runCommandLine(choose.find(' ') == std::string::npos ? choose : "\"" + choose + "\"");
    return true;
  }
  if (press.empty() && set.first.empty()) return false;
  print(promptText() + ": " + (press.empty() ? set.first + "=" + set.second : press));
  if (!press.empty()) session_.pressOption(press);
  else session_.setOption(set.first, set.second);
  return true;
}

// One option in the window. True when its value changed.
bool App::optionWidget(const OptionSpec& o, float width) {
  std::string label = o.label.empty() ? o.name : o.label, more;
  if (auto p = label.find(" ("); p != std::string::npos) more = label, label.erase(p);
  ImGui::PushID(o.name.c_str());
  bool changed = false;
  if (o.kind == OptionSpec::Toggle) {
    bool on = o.value == o.values.back();
    if (ImGui::Checkbox(label.c_str(), &on)) session_.setOption(o.name, on ? o.values.back() : o.values.front()), changed = true;
  } else if (o.kind == OptionSpec::Action) {
    if (ImGui::Button(label.c_str(), {-1, 0})) session_.pressOption(o.name), changed = true;
  } else {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label.c_str());
    if (!more.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", more.c_str());
    ImGui::SameLine(width * 0.45f);
    ImGui::SetNextItemWidth(-1);
    if (o.kind == OptionSpec::List) {
      if (ImGui::BeginCombo("##v", o.value.c_str())) {
        for (auto& v : o.values)
          if (ImGui::Selectable(v.c_str(), v == o.value)) session_.setOption(o.name, v), changed = true;
        ImGui::EndCombo();
      }
    } else if (o.name == "Font") {
      if (ImGui::BeginCombo("##v", o.value.c_str())) {
        for (auto& v : fontFamilies())
          if (ImGui::Selectable(v.c_str(), v == o.value)) session_.setOption(o.name, v), changed = true;
        ImGui::EndCombo();
      }
    } else if (o.kind == OptionSpec::Text && o.value.size() == 7 && o.value[0] == '#') {
      Color c = Color::fromHex(o.value, Color{255, 255, 255});
      float v[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
      if (ImGui::ColorEdit3("##v", v, ImGuiColorEditFlags_NoInputs))
        session_.setOption(o.name, Color{std::uint8_t(v[0] * 255 + 0.5f), std::uint8_t(v[1] * 255 + 0.5f), std::uint8_t(v[2] * 255 + 0.5f)}.toHex()), changed = true;
    } else {
      // The text being typed is kept here until it is finished (Enter, Tab or a click elsewhere).
      auto it = optionEdit_.find(o.name);
      std::string text = it == optionEdit_.end() ? o.value : it->second;
      bool enter = false;
      if (o.kind == OptionSpec::Text && o.name == "Text") {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();  // type the words straight away
        ImGui::InputTextMultiline("##v", &text, {-1, ImGui::GetTextLineHeight() * 4});
      } else {
        enter = ImGui::InputText("##v", &text, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        selectWholeOnDoubleClick();
      }
      if (ImGui::IsItemActive() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter)) {  // done writing
        session_.setOption(o.name, text);
        if (auto* in = session_.currentInput(); in && in->kind != InputKind::Point) session_.enter();
        ImGui::PopID();
        return true;
      }
      if (ImGui::IsItemActive()) {
        optionEdit_[o.name] = text;
        if (o.kind == OptionSpec::Text) session_.setOption(o.name, text);  // words show as they are typed
      } else if (it != optionEdit_.end()) {
        optionEdit_.erase(it);
        if (text != o.value) session_.setOption(o.name, text), changed = true;
      }
      if (enter) session_.setOption(o.name, text), changed = true;
    }
  }
  ImGui::PopID();
  return changed;
}

void App::optionWindow() {
  if (session_.status() != CommandSession::Status::Collecting) {
    optionEdit_.clear();
    return;
  }
  auto* in = session_.currentInput();
  if (!in || !(in->window || (prefs_.optionsInWindow && !session_.options().empty()))) return;
  const float u = uiPx(), width = 300 * u;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  // In the lower left of the views, clear of the tools and of the Top view.
  float left = 1e9f, bottom = 0;
  for (auto& v : views_)
    if (v.size.x > 1) left = std::min(left, v.pos.x), bottom = std::max(bottom, v.pos.y + v.size.y);
  if (bottom > 0) ImGui::SetNextWindowPos({left + 10 * u, bottom - 10 * u}, ImGuiCond_Appearing, {0, 1});
  ImGui::SetNextWindowSizeConstraints({width, 0}, {width * 1.6f, vp->WorkSize.y * 0.85f});
  std::string title = session_.command()->name + "###options";
  bool open = true;
  if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
    ImGui::TextWrapped("%s", in->prompt.c_str());
    ImGui::Separator();
    for (auto& o : session_.options())
      if (optionWidget(o, width)) break;  // the list may have changed
    in = session_.currentInput();
    // Why nothing shows: a loft that cannot close, corners too tight for a section.
    if (in && in->review && !previewNow_.label.empty() && previewNow_.shapes.empty() && previewNow_.moved.empty()) ImGui::TextWrapped("%s", previewNow_.label.c_str());
    if (in && (in->kind != InputKind::Point || in->minCount == 0)) {
      ImGui::Separator();
      if (ImGui::Button("OK", {width * 0.45f, 0})) session_.enter();
      ImGui::SameLine();
      if (ImGui::Button("Cancel", {width * 0.45f, 0})) open = false;
    }
  }
  ImGui::End();
  if (!open && session_.status() == CommandSession::Status::Collecting) session_.cancel();
}

// ---- live previews ----------------------------------------------------------------------------

namespace {
// Does the map keep straight lines straight, as far as a box tells?
bool straightMap(const std::function<Vec3(const Vec3&)>& map, const BBox& b) {
  if (!b.valid()) return true;
  const Vec3 d = b.max - b.min, o = map(b.min), x = map(b.min + Vec3{d.x, 0, 0}) - o, y = map(b.min + Vec3{0, d.y, 0}) - o, z = map(b.min + Vec3{0, 0, d.z}) - o;
  for (const Vec3 t : {Vec3{1, 1, 1}, Vec3{0.5, 0.5, 0.5}, Vec3{0.3, 0, 0}, Vec3{0, 0.3, 0}, Vec3{0, 0, 0.3}, Vec3{0.8, 0.2, 0.6}})
    if ((map(b.min + Vec3{d.x * t.x, d.y * t.y, d.z * t.z}) - (o + x * t.x + y * t.y + z * t.z)).length() > 1e-6 * (1 + b.diagonal())) return false;
  return true;
}
}  // namespace

// What the running command would make with the cursor's point as the answer. Worked out once a
// frame and shown in every view.
std::vector<render::OverlayLine> App::commandPreview() const {
  auto& s = const_cast<CommandSession&>(session_);
  auto* in = s.currentInput();
  previewFrame_ = ImGui::GetFrameCount();
  if (!in) {
    previewKept_.clear(), previewNow_ = {}, previewKey_.clear();
    return {};
  }
  const Color c{220, 60, 40}, soft{120, 120, 120};
  const bool point = in->kind == InputKind::Point, number = in->kind == InputKind::Number;
  const Plane kept = s.cplane;
  if (point && hoverView_ >= 0) s.cplane = views_[hoverView_].cam.cplane();
  // The rubber band costs nothing and always follows the mouse.
  std::vector<render::OverlayLine> band;
  if (point && in->rubberBand && hoverValid_)
    if (auto from = in->from ? in->from : s.lastPoint()) band.push_back({*from, hoverSnap_.point, soft});
  // A figure shown with the mouse: the line it is measured on.
  const bool measuring = number && hoverValid_ && s.measured(hoverSnap_.point).has_value();
  if (measuring)
    if (auto from = in->from ? in->from : s.lastPoint()) band.push_back({*from, hoverSnap_.point, soft});
  auto with = [&] {
    auto all = band;
    all.insert(all.end(), previewKept_.begin(), previewKept_.end());
    return all;
  };
  // What the preview depends on. The same again is not worked out again.
  std::string key;
  auto add = [&](const void* p, std::size_t n) { key.append(static_cast<const char*>(p), n); };
  auto num = [&](auto v) { add(&v, sizeof v); };
  num(s.stamp()), num(doc_.changeCounter()), num(s.answered()), num(s.pendingPoints().size()), num(s.pendingObjects().size());
  for (auto id : s.pendingObjects()) num(id);
  for (auto& o : s.options()) key += o.name + '=' + o.value + ';';
  const std::string question = key;  // all but where the mouse and the view are
  num(s.cplane.origin), num(s.cplane.xAxis), num(s.cplane.yAxis), num(hoverView_), num(activeView_);
  if ((point && hoverValid_) || measuring) num(hoverSnap_.point);
  const ImVec2 moved = ImGui::GetIO().MouseDelta;
  if (moved.x != 0 || moved.y != 0) previewMoved_ = ImGui::GetTime();
  if (question != previewQuestion_) previewQuestion_ = question, previewKept_.clear(), previewNow_ = {}, previewKey_.clear();
  // A preview that is slow to make waits until the mouse rests; a very slow one is made once per question.
  const bool wait = (previewCost_ > 0.1 && ImGui::GetTime() - previewMoved_ < 0.25) || (previewCost_ > 1.5 && !previewKey_.empty());
  if (key == previewKey_ || wait) {
    s.cplane = kept;
    return with();
  }
  previewKey_ = key;
  previewKept_.clear();
  previewNow_ = {};
  const double began = trace::Timer::now();
  struct Took {
    double began;
    double& cost;
    ~Took() { cost = (trace::Timer::now() - began) / 1000; }
  } took{began, previewCost_};
  auto pv = s.preview((point || number) && hoverValid_ ? std::optional<Vec3>(hoverSnap_.point) : std::nullopt);
  s.cplane = kept;
  auto& out = previewKept_;
  if (!pv) return with();
  previewNow_ = *pv;
  // Objects drawn where they would land: their own edges while that is quick, then boxes.
  std::size_t budget = 80000;
  for (auto& [id, map] : pv->moved) {
    if (out.size() > 200000) break;
    auto it = cache_.entries().find(refObject(id));
    if (it == cache_.entries().end() || !it->second.mesh) {
      previewKey_.clear();  // not drawn yet: look again next time
      continue;
    }
    const DisplayMesh& m = *it->second.mesh;
    std::size_t n = 0;
    for (auto& pl : m.edgePolylines) n += pl.size();
    if (n == 0 || n > budget) {
      const BBox& b = m.box;
      if (!b.valid()) continue;
      Vec3 k[8];
      for (int i = 0; i < 8; ++i) k[i] = map({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z});
      if (b.diagonal() < 1e-9) {  // a point object: a small cross
        double r = views_[activeView_].cam.mmPerPixel(std::max(1.0f, views_[activeView_].size.y)) * 5;
        for (Vec3 d : {Vec3{r, 0, 0}, Vec3{0, r, 0}, Vec3{0, 0, r}}) out.push_back({k[0] - d, k[0] + d, c});
        continue;
      }
      for (int i = 0; i < 8; ++i)
        for (int e = 1; e < 8; e <<= 1)
          if (!(i & e)) out.push_back({k[i], k[i | e], c});
      continue;
    }
    budget -= n;
    const bool bends = !straightMap(map, m.box);
    // A straight edge under a bending map is drawn in as many pieces as its curve asks for.
    std::function<void(const Vec3&, const Vec3&, const Vec3&, const Vec3&, int)> piece = [&](const Vec3& a, const Vec3& b, const Vec3& A, const Vec3& B, int more) {
      const Vec3 h = (a + b) * 0.5, H = map(h);
      if (more > 3 || (more > 0 && (H - (A + B) * 0.5).length() > 2e-3 * (B - A).length())) {
        piece(a, h, A, H, more - 1), piece(h, b, H, B, more - 1);
        return;
      }
      out.push_back({A, B, c});
    };
    const double fine = m.box.diagonal() / 60;
    for (auto& pl : m.edgePolylines) {
      Vec3 prev;
      for (std::size_t i = 0; i < pl.size(); ++i) {
        const Vec3 q = map(pl[i]);
        if (i && bends && (pl[i] - pl[i - 1]).length() > fine) piece(pl[i - 1], pl[i], prev, q, 5);
        else if (i) out.push_back({prev, q, c});
        prev = q;
      }
    }
  }
  auto drawShape = [&](const TopoDS_Shape& sh) {
    if (sh.IsNull()) return;
    auto lines = [&](const DisplayMesh& m) {
      for (auto& pl : m.edgePolylines)
        for (std::size_t i = 1; i < pl.size(); ++i) out.push_back({pl[i - 1], pl[i], c});
    };
    lines(tessellate(sh));
    // Curved faces get their isocurves too, as in Rhino: a ball has one seam and would show as a lone arc.
    BRep_Builder build;
    TopoDS_Compound curved;
    build.MakeCompound(curved);
    int n = 0;
    for (TopExp_Explorer f(sh, TopAbs_FACE); f.More() && n <= 200; f.Next())
      if (BRepAdaptor_Surface(TopoDS::Face(f.Current()), false).GetType() != GeomAbs_Plane) build.Add(curved, f.Current()), ++n;
    if (n > 0 && n <= 200) {
      TessellationOptions opt;
      opt.isocurves = 1;
      const DisplayMesh m = tessellate(curved, opt);
      // Isocurves are segments belonging to no edge, told from the mesh's own middle.
      auto at = [&](std::size_t i) { return m.origin + Vec3{m.edgePoints[i], m.edgePoints[i + 1], m.edgePoints[i + 2]}; };
      for (std::size_t i = 0; i < m.segmentEdge.size() && 6 * i + 5 < m.edgePoints.size(); ++i)
        if (m.segmentEdge[i] == 0) out.push_back({at(6 * i), at(6 * i + 3), c});
    }
  };
  for (auto& [a, b] : pv->lines) out.push_back({a, b, soft});
  for (auto& sh : pv->shapes) drawShape(sh);
  for (auto& a : previewNow_.notes) {
    try {
      drawShape(drafting::build(a));  // also fills in the letters, drawn by drawAnnotations
    } catch (...) {
    }
  }
  return with();
}

// The figure beside the cursor: a factor, an angle, a count.
void App::drawPreviewLabel(const ViewPanel& v, ImDrawList* dl) const {
  if (session_.status() != CommandSession::Status::Collecting || previewFrame_ != ImGui::GetFrameCount() ||
      previewNow_.label.empty() || hoverView_ < 0 || &v != &views_[hoverView_])
    return;
  const float u = uiPx();
  ImVec2 m = ImGui::GetIO().MousePos, ts = ImGui::CalcTextSize(previewNow_.label.c_str());
  ImVec2 at{m.x + 16 * u, m.y + 18 * u};
  const ImVec2 lim = dl->GetClipRectMax();  // keep the figure inside the view
  if (at.x + ts.x + 6 * u > lim.x) at.x = m.x - ts.x - 16 * u;
  if (at.y + ts.y + 4 * u > lim.y) at.y = m.y - ts.y - 18 * u;
  dl->AddRectFilled({at.x - 4 * u, at.y - 2 * u}, {at.x + ts.x + 4 * u, at.y + ts.y + 2 * u}, IM_COL32(255, 255, 255, 225), 3 * u);
  dl->AddText(at, IM_COL32(20, 20, 20, 255), previewNow_.label.c_str());
}

}  // namespace ak::app
