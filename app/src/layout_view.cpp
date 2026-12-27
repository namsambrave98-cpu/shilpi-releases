#include "layout_view.hpp"

#include <akriti/sheet_templates.hpp>

#include "app.hpp"
#include "draft/ui.hpp"
#include "file_dialog.hpp"
#include "layers_panel.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/sheets.hpp>

#include "glass.hpp"
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <sstream>
#include <utility>

namespace ak::app {

namespace {

constexpr int kPage = 4, kDetail = 5;               // places in App::views_
const char* kModes[] = {"Wireframe", "Hidden", "Technical", "Shaded", "Ghosted", "Rendered"};
const char* kViews[] = {"Top", "Bottom", "Front", "Back", "Right", "Left", "Perspective", "Isometric"};
const char* kUnits[] = {"mm", "cm", "inch"};
const double kUnitMm[] = {1, 10, 25.4};

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string fileName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
ImU32 im(const Color& c, int a = 255) { return IM_COL32(c.r, c.g, c.b, a); }
bool same(const render::Camera& a, const render::Camera& b) {
  auto close = [](double x, double y) { return std::abs(x - y) <= 1e-9 * std::max({1.0, std::abs(x), std::abs(y)}); };
  return a.kind == b.kind && a.parallel == b.parallel && (a.target - b.target).length() < 1e-9 * std::max(1.0, a.target.length()) &&
         close(a.distance, b.distance) && close(a.orthoHeight, b.orthoHeight) && close(a.yawDeg, b.yawDeg) && close(a.pitchDeg, b.pitchDeg) &&
         close(a.rollDeg, b.rollDeg) && close(a.fovYDeg, b.fovYDeg);
}

}  // namespace

LayoutsUi::LayoutsUi(App& app) : a_(app) {
  for (int i : {kPage, kDetail}) {
    a_.views_[i].vr = std::make_unique<render::ViewportRenderer>(a_.gpu_, a_.cache_);
    a_.views_[i].cam.kind = render::ViewKind::Top;
  }
  render::printDetailsWith(a_.gpu_);
}
LayoutsUi::~LayoutsUi() = default;

void LayoutsUi::run(const std::function<void()>& f) {
  try {
    f();
  } catch (const std::exception& e) {
    a_.print(e.what());
  }
}

const BBox& LayoutsUi::modelBox() {
  if (modelBoxAt_ != a_.doc_.changeCounter()) {
    modelBoxAt_ = a_.doc_.changeCounter();
    modelBox_ = BBox{};
    for (auto& [id, o] : a_.doc_.state().objects)
      if (o->space == 0) modelBox_.add(measure::box(*o));
  }
  return modelBox_;
}

double LayoutsUi::pixelsPerMm() const {
  const ViewPanel& v = a_.views_[kPage];
  return 1 / v.cam.mmPerPixel(std::max(1.f, v.size.y - 2));
}

ImVec2 LayoutsUi::toScreen(double x, double y) const {
  const ViewPanel& v = a_.views_[kPage];
  const float w = v.size.x - 2, h = v.size.y - 2;
  double px = 0, py = 0;
  v.cam.project({x, y, 0}, w, h, px, py);
  return {float(v.pos.x + 1 + px), float(v.pos.y + 1 + py)};
}

// ================================================================ the screen

bool LayoutsUi::area(const ImVec2& pos, const ImVec2& size) {
  Document& doc = a_.doc_;
  // A page or detail can go by undo, by a command or with a new document.
  ViewContext v = doc.view();
  if (v.layout && !doc.layout(v.layout)) v = {};
  if (v.detail)
    if (auto o = doc.get(v.detail); !o || !o->detail || o->space != v.layout) v.detail = 0;
  doc.setView(v);
  std::erase_if(shown_, [&](auto& s) { return !doc.get(s.first); });

  if (v.layout != last_) {
    if (!last_) modelView_ = a_.activeView_;
    a_.activeView_ = v.layout ? kPage : App::modelView(modelView_) ? modelView_ : 3;
    if (v.layout) a_.views_[kPage].fitPending = true;
    a_.gumball_.active = Gumball::None;
    last_ = v.layout;
  }
  if (!v.layout) {
    if (!App::modelView(a_.activeView_)) a_.activeView_ = 3;
    return false;
  }
  page(pos, size);
  return true;
}

void LayoutsUi::page(const ImVec2& pos, const ImVec2& size) {
  Document& doc = a_.doc_;
  const ViewContext v = doc.view();
  ViewPanel& pg = a_.views_[kPage];
  pg.pos = pos, pg.size = size;
  if (v.detail != active_) {
    storeActive(true);
    active_ = v.detail;
    activeKey_.clear();
    a_.activeView_ = active_ ? kDetail : kPage;
  }
  a_.viewport(pg, kPage);
  if (!active_) return;
  auto o = doc.get(active_);
  if (!o) return;
  ViewPanel& d = a_.views_[kDetail];
  const layouts::Rect f = activeFrame_ = layouts::frameOf(*o);
  // The document's view, unless it is being moved right now.
  const std::string key = std::to_string(o->revision);
  if (key != activeKey_) {
    activeKey_ = key;
    d.cam = render::detailCamera(*o, modelBox());
    stored_ = d.cam;
    movedAt_ = -1;
  }
  d.locked = o->detail->locked;
  d.title = title(kDetail);
  // Its frame on the screen, cut where it runs out of the page view.
  const ImVec2 a = toScreen(f.x0, f.y1), b = toScreen(f.x1, f.y0);
  const ImVec2 p{std::max(a.x, pos.x + 1), std::max(a.y, pos.y + 1)}, q{std::min(b.x, pos.x + size.x - 1), std::min(b.y, pos.y + size.y - 1)};
  if (q.x - p.x < 8 || q.y - p.y < 8) return;
  const double w = std::max(1.f, b.x - a.x), h = std::max(1.f, b.y - a.y);
  d.pos = {p.x - 1, p.y - 1}, d.size = {q.x - p.x + 2, q.y - p.y + 2};
  d.cam.crop = render::Camera::Crop{(p.x - a.x) / w, (p.y - a.y) / h, (q.x - a.x) / w, (q.y - a.y) / h};
  d.cam.sceneRadius = render::detailCamera(*o, modelBox()).sceneRadius;
  a_.viewport(d, kDetail);
  // Windows that never come forward by a click are laid from the back, so the page goes under.
  if (ImGuiWindow *under = ImGui::FindWindowByName("##view4"), *over = ImGui::FindWindowByName("##view5"); under && over)
    ImGui::BringWindowToDisplayBehind(under, over);
  // A locked detail stays as it is: the wheel and the right button move the page under it.
  ImGuiIO& io = ImGui::GetIO();
  if (d.locked && io.MousePos.x >= p.x && io.MousePos.x <= q.x && io.MousePos.y >= p.y && io.MousePos.y <= q.y && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
    const float pw = pg.size.x - 2, ph = pg.size.y - 2;
    if (io.MouseWheel != 0) pg.cam.zoomAt(std::pow(0.85, io.MouseWheel), io.MousePos.x - pos.x - 1, io.MousePos.y - pos.y - 1, pw, ph);
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 4))
      pg.cam.pan(io.MouseDelta.x, io.MouseDelta.y, ph);
  }
  // The active detail's thick frame, just inside it so that other windows stay in front.
  if (ImGuiWindow* w5 = ImGui::FindWindowByName("##view5")) {
    ImDrawList* dl = w5->DrawList;
    dl->PushClipRect(pos, {pos.x + size.x, pos.y + size.y});
    dl->AddRect({a.x - 1, a.y - 1}, {b.x + 1, b.y + 1}, IM_COL32(20, 20, 20, 255), 0.f, 3 * uiPx());
    dl->PopClipRect();
  }
  storeActive(false);
}

// Moving the view inside a detail is one undo step, taken when the hand rests.
void LayoutsUi::storeActive(bool now) {
  if (!active_) return;
  auto o = a_.doc_.get(active_);
  if (!o || !o->detail) return;
  render::Camera& cam = a_.views_[kDetail].cam;
  if (same(cam, stored_)) return;
  if (movedAt_ < 0) movedAt_ = ImGui::GetTime();
  ImGuiIO& io = ImGui::GetIO();
  if (io.MouseWheel != 0 || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) movedAt_ = ImGui::GetTime();
  if (!now && ImGui::GetTime() - movedAt_ < 0.35) return;
  if (o->detail->locked) {
    cam = stored_;
    return;
  }
  run([&] { layouts::editDetail(a_.doc_, active_, "Detail view", [&](DetailView& d) { render::storeCamera(cam, activeFrame_, d); }); });
  stored_ = cam;
  if (auto n = a_.doc_.get(active_)) activeKey_ = std::to_string(n->revision);
  movedAt_ = -1;
}

void LayoutsUi::enter(ObjectId d) {
  auto o = d ? a_.doc_.get(d) : nullptr;
  a_.doc_.setView({a_.doc_.view().layout, o ? d : 0});
}

bool LayoutsUi::passive(int index) const { return index == kPage && a_.doc_.view().detail; }

void LayoutsUi::clickedTwice(int index, ImVec2 m) {
  const ViewContext v = a_.doc_.view();
  if (index != kPage || !v.layout) return;
  const ViewPanel& pg = a_.views_[kPage];
  auto r = pg.cam.rayAt(m.x - pg.pos.x - 1, m.y - pg.pos.y - 1, pg.size.x - 2, pg.size.y - 2);
  auto o = layouts::detailAt(a_.doc_, v.layout, r.origin.x, r.origin.y);
  enter(o && o->id != v.detail ? o->id : 0);
}

void LayoutsUi::fit(ViewPanel& v, double aspect) {
  if (&v == &a_.views_[kPage]) {
    auto* l = a_.doc_.layout(a_.doc_.view().layout);
    if (!l) return;
    v.cam.setView(render::ViewKind::Top);
    v.cam.customCPlane = Plane::worldXY();
    v.cam.target = {l->width / 2, l->height / 2, 0};
    v.cam.sceneRadius = std::hypot(l->width, l->height);
    v.cam.orthoHeight = std::max(l->height, l->width / std::max(aspect, 1e-6)) * 1.06;
  } else if (auto o = a_.doc_.get(active_); o && o->detail && !o->detail->locked) {
    DetailView d = *o->detail;
    render::storeCamera(v.cam, activeFrame_, d);
    layouts::fit(a_.doc_, d, activeFrame_.width(), activeFrame_.height());
    Object t = *o;
    t.detail = d;
    auto crop = v.cam.crop;
    v.cam = render::detailCamera(t, modelBox());
    v.cam.crop = crop;
  }
}

void LayoutsUi::prepare(ViewPanel& v, int index) {
  if (index == kPage) {
    v.opt.view = {a_.doc_.view().layout, 0};
    v.opt.grid = v.opt.axes = false;
    v.opt.transparent = true;
    v.opt.shaded = v.opt.edges = true;
    v.opt.rendered = v.opt.xray = false;
    v.opt.background = {1, 1, 1, 1};
    v.opt.pixelsPerMm = float(pixelsPerMm() * ImGui::GetIO().DisplayFramebufferScale.x);
    v.opt.patternScale = v.opt.hatchScale = 1;       // a page is paper
  } else if (index == kDetail) {
    auto o = a_.doc_.get(active_);
    if (!o || !o->detail) return;
    Object t = *o;
    render::storeCamera(v.cam, activeFrame_, *t.detail);
    const auto old = v.opt;
    v.opt = render::detailOptions(a_.doc_, t, pixelsPerMm() * ImGui::GetIO().DisplayFramebufferScale.x);
    v.opt.printDisplay = old.printDisplay, v.opt.displayColors = old.displayColors, v.opt.linetypes = old.linetypes, v.opt.showHidden = old.showHidden;
  } else {
    v.opt.view = {0, 0, index};
  }
}

std::string LayoutsUi::title(int index) const {
  if (index == kPage) return "";
  auto o = a_.doc_.get(active_);
  if (!o || !o->detail) return "";
  render::Camera c = a_.views_[kDetail].cam;
  DetailView d = *o->detail;
  render::storeCamera(c, activeFrame_, d);
  std::string t = d.title.empty() ? d.kind : d.title;
  return t + "  " + layouts::scaleText(d, unitToMm(a_.doc_.state().units)) + (d.locked ? "  locked" : "");
}

// Paper, margins and what every detail shows, under the page's own lines.
void LayoutsUi::underlay(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 avail) {
  if (index != kPage) return;
  Document& doc = a_.doc_;
  auto* l = doc.layout(doc.view().layout);
  if (!l) return;
  const float u = uiPx();
  dl->AddRectFilled(p0, {p0.x + avail.x, p0.y + avail.y}, IM_COL32(118, 120, 124, 255));
  const ImVec2 a = toScreen(0, l->height), b = toScreen(l->width, 0);
  dl->AddRectFilled({a.x + 4 * u, a.y + 4 * u}, {b.x + 4 * u, b.y + 4 * u}, IM_COL32(0, 0, 0, 60));
  dl->AddRectFilled(a, b, ink(a_.prefs_.colLayout));
  dl->AddRect(a, b, IM_COL32(60, 60, 60, 255));
  if (l->marginLeft + l->marginRight + l->marginTop + l->marginBottom > 0) {
    const ImVec2 c = toScreen(l->marginLeft, l->height - l->marginTop), d = toScreen(l->width - l->marginRight, l->marginBottom);
    const float dash = 6 * u;
    for (float x = c.x; x < d.x; x += 2 * dash)
      for (float y : {c.y, d.y}) dl->AddLine({x, y}, {std::min(x + dash, d.x), y}, IM_COL32(150, 150, 150, 255));
    for (float y = c.y; y < d.y; y += 2 * dash)
      for (float x : {c.x, d.x}) dl->AddLine({x, y}, {x, std::min(y + dash, d.y)}, IM_COL32(150, 150, 150, 255));
  }
  for (auto& o : layouts::detailsOn(doc, l->id))
    if (o->id != active_ && doc.isVisible(*o, {l->id, 0})) drawDetail(dl, *o, p0, avail);
  (void)v;
}

void LayoutsUi::drawDetail(ImDrawList* dl, const Object& o, ImVec2 p0, ImVec2 avail) {
  const layouts::Rect f = layouts::frameOf(o);
  const ImVec2 a = toScreen(f.x0, f.y1), b = toScreen(f.x1, f.y0);
  const ImVec2 p{std::max(a.x, p0.x), std::max(a.y, p0.y)}, q{std::min(b.x, p0.x + avail.x), std::min(b.y, p0.y + avail.y)};
  if (q.x - p.x < 2 || q.y - p.y < 2) return;
  Shown& s = shown_[o.id];
  if (!s.vr) s.vr = std::make_unique<render::ViewportRenderer>(a_.gpu_, a_.cache_);
  const float fb = ImGui::GetIO().DisplayFramebufferScale.x;
  const auto w = std::uint32_t(std::max(1.f, std::round((q.x - p.x) * fb))), h = std::uint32_t(std::max(1.f, std::round((q.y - p.y) * fb)));
  render::Camera cam = render::detailCamera(o, modelBox());
  const double fw = std::max(1.f, b.x - a.x), fh = std::max(1.f, b.y - a.y);
  cam.crop = render::Camera::Crop{(p.x - a.x) / fw, (p.y - a.y) / fh, (q.x - a.x) / fw, (q.y - a.y) / fh};
  char key[200];
  std::snprintf(key, sizeof key, "%llu %u %u %.4f %.4f %.4f %.4f %d %d", (unsigned long long)a_.doc_.changeCounter(), w, h, a.x - p.x, a.y - p.y,
                fw, fh, int(a_.printDisplay_) + 2 * int(a_.printColors_), int(a_.linetypeDisplay_));
  if (s.key != key) {                                // drawing every detail every frame would be slow
    s.key = key;
    render::DisplayOptions opt = render::detailOptions(a_.doc_, o, pixelsPerMm() * fb);
    opt.printDisplay = a_.printDisplay_, opt.displayColors = !a_.printColors_, opt.linetypes = a_.linetypeDisplay_;
    s.vr->resize(w, h);
    s.vr->render(a_.doc_, cam, opt);
  }
  dl->AddImage(ImTextureRef(ImTextureID(s.vr->colorView())), p, q, {0, 0}, {s.vr->uvRight(), s.vr->uvBottom()});
  // Texts and dimensions of the model, as the views draw them.
  dl->PushClipRect(p, q, true);
  auto proj = [&](const Vec3& m, ImVec2& out) {
    double x, y;
    if (!layouts::toPage(o, m, x, y)) return false;
    out = toScreen(x, y);
    return true;
  };
  const ViewContext before = a_.doc_.view();
  a_.doc_.peekView({o.space, o.id});
  std::vector<ObjectId> ids;
  for (auto& t : *a_.doc_.special())
    if (t->space == 0 && a_.doc_.isVisible(*t)) ids.push_back(t->id);
  a_.drawHatchBackgrounds(dl, ids, proj);
  for (auto id : ids) {
    auto t = a_.doc_.get(id);
    const Color c = a_.doc_.displayColor(*t);
    if (t->drafting && t->drafting->arrows) a_.drawCurveArrows(*t, dl, c, proj);
    if (t->annotation) a_.drawAnnotation(a_.views_[a_.activeView_], dl, kNoObject, *t->annotation, c, proj);
  }
  a_.doc_.peekView(before);
  dl->PopClipRect();
}

// Object snaps reach the model through the details, so dimensions on the page can be placed on it.
bool LayoutsUi::snapThrough(const ViewPanel& v, double px, double py, double w, double h, std::string& kind, Vec3& at) {
  const ViewContext c = a_.doc_.view();
  if (&v != &a_.views_[kPage] || c.detail || !c.layout) return false;
  auto r = v.cam.rayAt(px, py, w, h);
  auto o = layouts::detailAt(a_.doc_, c.layout, r.origin.x, r.origin.y);
  if (!o) return false;
  const layouts::Rect f = layouts::frameOf(*o);
  const double k = 1 / v.cam.mmPerPixel(h);          // pixels for a mm of page
  render::Camera cam = render::detailCamera(*o, modelBox());
  SnapSettings s = a_.snaps_;
  s.radiusPx = a_.snaps_.radiusPx * uiPx();
  s.hideBehind = o->detail->display != "Wireframe" && o->detail->display != "Ghosted";
  a_.doc_.peekView({c.layout, o->id});               // snap to what this detail shows
  SnapResult found;
  run([&] { found = snap(a_.doc_, a_.cache_, cam, (r.origin.x - f.x0) * k, (f.y1 - r.origin.y) * k, f.width() * k, f.height() * k, s); });
  a_.doc_.peekView(c);
  double x, y;
  if (!found.snapped || !layouts::toPage(*o, found.point, x, y)) return false;
  at = {x, y, 0};
  kind = found.kind;
  return true;
}

// ================================================================ tabs and menus

// The strip under the views: the model views, the layout pages and the drawing sheets.
void LayoutsUi::tabs(const ImVec2& pos, const ImVec2& size) {
  Document& doc = a_.doc_;
  const float u = uiPx();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * u, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
  beginPinned("##viewtabs", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
                                          ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_HorizontalScrollbar);
  // More tabs than fit: the wheel moves them along.
  if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 60 * u);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto tab = [&](const std::string& id, const std::string& text, bool on) {
    const ImVec2 ts = ImGui::CalcTextSize(text.c_str()), p = ImGui::GetCursorScreenPos(), b{ts.x + 18 * u, size.y - 2 * u};
    ImGui::PushID(id.c_str());
    const bool hit = ImGui::InvisibleButton("t", b);
    ImGui::PopID();
    if (on || ImGui::IsItemHovered())
      dl->AddRectFilled(p, {p.x + b.x, p.y + b.y}, ImGui::GetColorU32(on ? ImGuiCol_TabSelected : ImGuiCol_TabHovered), 4 * u,
                        ImDrawFlags_RoundCornersBottom);
    if (on) dl->AddLine({p.x, p.y + 1}, {p.x + b.x, p.y + 1}, IM_COL32(217, 115, 26, 255), 2 * u);
    dl->AddText({p.x + 9 * u, p.y + (b.y - ts.y) / 2}, ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled), text.c_str());
    ImGui::SameLine(0, 2 * u);
    return hit;
  };
  const LayoutId open = doc.view().layout;
  const bool sheet = a_.sheetPreview_ >= 0;
  for (auto& pn : std::vector<App::Pane>(a_.panes_)) {
    const int i = pn.view;
    const bool on = !open && !sheet && a_.activeView_ == i;
    if (tab("v" + std::to_string(i), render::viewName(a_.views_[i].cam.kind), on)) {
      doc.setView({});
      a_.sheetPreview_ = -1;
      modelView_ = a_.activeView_ = i;
      if (a_.maximized_ >= 0) a_.maximized_ = i;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) a_.maximized_ = a_.maximized_ < 0 ? i : -1;
  }
  bool menu = false;
  for (auto& l : std::vector<Layout>(doc.state().layouts.begin(), doc.state().layouts.end())) {
    if (tab("p" + std::to_string(l.id), l.name, l.id == open && !sheet)) doc.setView({l.id, 0}), a_.sheetPreview_ = -1;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) menuFor_ = l.id, menu = true;
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) propsFor_ = l.id, props_ = front_ = true;
    dragPage(l.id, false);
  }
  if (tab("+", "+", false)) new_ = front_ = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("New layout");
  const auto drawn = sheets::load(doc);
  for (int i = 0; i < int(drawn.size()); ++i)
    if (tab("s" + std::to_string(i), drawn[i].name, a_.sheetPreview_ == i)) a_.sheetPreview_ = a_.sheetSel_ = i, doc.setView({});
  if (menu) ImGui::OpenPopup("tabmenu");
  if (ImGui::BeginPopup("tabmenu")) {
    layoutMenu(menuFor_);
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

// The last item drawn stands for a page: dragging it onto another one moves it there.
void LayoutsUi::dragPage(LayoutId id, bool several) {
  Document& doc = a_.doc_;
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
    ImGui::SetDragDropPayload("page", &id, sizeof id);
    const Layout* l = doc.layout(id);
    ImGui::TextUnformatted(several && sel_.count(id) && sel_.size() > 1 ? (std::to_string(sel_.size()) + " layouts").c_str() : l ? l->name.c_str() : "");
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("page")) {
      LayoutId from = 0;
      std::memcpy(&from, p->Data, sizeof from);
      int a = -1, b = -1, i = 0;
      for (auto& l : doc.state().layouts) {
        if (l.id == from) a = i;
        if (l.id == id) b = i;
        ++i;
      }
      if (a >= 0 && b >= 0 && a != b) run([&] { layouts::move(doc, several && sel_.count(from) ? sel_ : std::set<LayoutId>{from}, b - a); });
    }
    ImGui::EndDragDropTarget();
  }
}

void LayoutsUi::layoutMenu(LayoutId id) {
  Document& doc = a_.doc_;
  if (!doc.layout(id)) return;
  // On one of several picked rows of the panel it means all of them.
  const std::vector<LayoutId> all = panel_ && sel_.size() > 1 && sel_.count(id) && inPanel_ ? std::vector<LayoutId>(sel_.begin(), sel_.end()) : std::vector<LayoutId>{id};
  const std::string many = all.size() > 1 ? " " + std::to_string(all.size()) + " layouts" : "";
  if (ImGui::MenuItem("Set current")) doc.setView({id, 0});
  ImGui::Separator();
  if (ImGui::MenuItem("New layout...")) new_ = front_ = true;
  if (ImGui::MenuItem(("Duplicate" + many).c_str())) run([&] {
      Transaction tx(doc, "Copy layout");
      LayoutId last = 0;
      for (auto i : all) last = layouts::copy(doc, i);
      doc.setView({last, 0});
    });
  if (ImGui::MenuItem(("Delete" + many).c_str())) run([&] {
      Transaction tx(doc, "Delete layout");
      for (auto i : all) layouts::remove(doc, i);
    });
  if (ImGui::MenuItem("Rename", "F2")) startRename(id);
  ImGui::Separator();
  if (ImGui::MenuItem(inPanel_ ? "Move up" : "Move left")) layouts::move(doc, {all.begin(), all.end()}, -1);
  if (ImGui::MenuItem(inPanel_ ? "Move down" : "Move right")) layouts::move(doc, {all.begin(), all.end()}, 1);
  ImGui::Separator();
  if (ImGui::MenuItem("New detail")) {
    doc.setView({id, 0});
    a_.startCommand("Detail");
  }
  if (ImGui::MenuItem("Add title block")) run([&] {
      Transaction tx(doc, "Title block");
      for (auto i : all) layouts::addTitleBlock(doc, i);
    });
  if (ImGui::MenuItem(("Print" + many + "...").c_str())) {
    if (all.size() > 1) openPrint(), chosen_ = {all.begin(), all.end()}, which_ = 2;
    else openPrint(id);
  }
  if (ImGui::MenuItem("Properties...")) propsFor_ = id, props_ = front_ = true;
}

void LayoutsUi::menu() {
  if (!ImGui::BeginMenu("Layout")) return;
  Document& doc = a_.doc_;
  const ViewContext v = doc.view();
  const bool page = v.layout != 0;
  if (ImGui::MenuItem("New layout...")) new_ = front_ = true;
  if (ImGui::MenuItem("New sheet from template...")) templates_.open = templates_.front = true;
  if (ImGui::MenuItem("Layouts panel")) panel_ = front_ = true;
  if (ImGui::MenuItem("Copy layout", nullptr, false, page)) a_.runCommandLine("CopyLayout - -");
  if (ImGui::MenuItem("Layout properties...", nullptr, false, page)) propsFor_ = v.layout, props_ = front_ = true;
  if (ImGui::MenuItem("Import layouts...")) command("ImportLayout");
  if (ImGui::MenuItem("Add title block", nullptr, false, page && !v.detail)) a_.runCommandLine("AddTitleBlock -");
  ImGui::Separator();
  if (ImGui::MenuItem("Add detail", nullptr, false, page && !v.detail)) a_.startCommand("Detail");
  const bool dets = !doc.selection().empty() && std::all_of(doc.selection().begin(), doc.selection().end(), [&](ObjectId id) {
    auto o = doc.get(id);
    return o && o->detail;
  });
  if (ImGui::MenuItem("Projected detail", nullptr, false, page && !v.detail)) a_.startCommand("FromDetail");
  if (ImGui::BeginMenu("Detail from view", page && !v.detail)) {
    for (auto& pn : a_.panes_)
      if (const char* n = render::viewName(a_.views_[std::size_t(pn.view)].cam.kind); ImGui::MenuItem((std::string(n) + "##" + std::to_string(pn.view)).c_str())) viewToDetail(pn.view);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem("Detail to view", nullptr, false, page)) command("CopyDetailToViewport");
  if (ImGui::MenuItem("Detail scale", nullptr, false, dets)) a_.startCommand("DetailScale");
  if (ImGui::MenuItem("Lock detail", nullptr, false, dets)) a_.startCommand("DetailLock");
  if (ImGui::MenuItem("Unlock detail", nullptr, false, dets)) a_.startCommand("DetailUnlock");
  ImGui::Separator();
  if (ImGui::MenuItem("Hide in detail", nullptr, false, v.detail != 0)) a_.startCommand("HideInDetail");
  if (ImGui::MenuItem("Hide in other details", nullptr, false, v.detail != 0)) a_.startCommand("HideInOtherDetails");
  if (ImGui::MenuItem("Show in detail", nullptr, false, v.detail != 0)) a_.startCommand("ShowInDetail");
  if (ImGui::MenuItem("Hide layers in detail", nullptr, false, v.detail != 0)) a_.startCommand("HideLayersInDetail");
  if (ImGui::MenuItem("Show layers in detail", nullptr, false, v.detail != 0)) a_.runCommandLine("ShowLayersInDetail *");
  if (ImGui::MenuItem("Change space", nullptr, false, page)) a_.startCommand("ChangeSpace");
  if (ImGui::MenuItem("Back to the page", nullptr, false, v.detail != 0)) enter(0);
  ImGui::Separator();
  if (ImGui::MenuItem("Print display", nullptr, a_.printDisplay_)) a_.runCommandLine("PrintDisplay");
  if (ImGui::MenuItem("Print...", "Ctrl+P")) openPrint();
  ImGui::EndMenu();
}

void LayoutsUi::viewToDetail(int from) {
  Document& doc = a_.doc_;
  const ViewContext ctx = doc.view();
  if (!ctx.layout) return a_.print("Open a layout first: details sit on a page");
  const ViewPanel& v = a_.views_[std::size_t(from)];
  const double high = std::max(1.f, v.size.y), mm = v.cam.mmPerPixel(high);
  const double width = std::max(1.f, v.size.x) * mm, height = high * mm;
  DetailView d;
  render::storeCamera(v.cam, {0, 0, 1, 1}, d);
  d.title = render::viewName(v.cam.kind);
  d.display = v.opt.rendered ? "Rendered" : v.opt.xray ? "Ghosted" : v.opt.shaded ? "Shaded" : "Wireframe";
  std::vector<ObjectId> into;
  for (auto& o : layouts::detailsOn(doc, ctx.layout))
    if (doc.selection().count(o->id) || o->id == ctx.detail) into.push_back(o->id);
  run([&] {
    Transaction tx(doc, "View to detail");
    if (into.empty()) {
      const ObjectId id = layouts::addViewDetail(doc, ctx.layout, d, width, height);
      doc.selectOnly({id});
      a_.print("New detail at " + layouts::scaleText(*doc.get(id)->detail, unitToMm(doc.state().units)) + "; drag it to its place");
    } else {
      for (auto id : into) layouts::setDetailView(doc, id, d, width, height);
      a_.print(std::to_string(into.size()) + (into.size() == 1 ? " detail now looks as " : " details now look as ") + d.title);
    }
  });
}

bool LayoutsUi::command(const std::string& line) {
  std::stringstream ss(line);
  std::string head, arg;
  ss >> head;
  std::getline(ss >> std::ws, arg);
  const std::string h = lower(head);
  Document& doc = a_.doc_;
  const auto& all = doc.state().layouts;
  if (h == "layout" && arg.empty()) return new_ = front_ = true;
  if (h == "layouts") return panel_ = front_ = true;
  if (h == "print" && arg.empty()) return openPrint(), true;
  if (h == "sheettemplate" && arg.empty()) return templates_.open = templates_.front = true;
  if (h == "layoutproperties") {
    propsFor_ = doc.view().layout;
    if (!propsFor_) a_.print("Open a layout first");
    else props_ = front_ = true;
    return true;
  }
  if (h == "nextpage" || h == "previouspage") {
    if (all.empty()) return a_.print("There are no layouts yet"), true;
    int at = -1;
    for (std::size_t i = 0; i < all.size(); ++i)
      if (all[i].id == doc.view().layout) at = int(i);
    const int n = int(all.size());
    at = h == "nextpage" ? (at + 1) % n : (at <= 0 ? n - 1 : at - 1);
    doc.setView({all[std::size_t(at)].id, 0});
    return true;
  }
  if (h == "copyviewporttodetail") {
    // With details selected they take the view over; else a new one is made in the middle of the page.
    int from = -1;
    for (auto& p : a_.panes_)
      if (lower(render::viewName(a_.views_[std::size_t(p.view)].cam.kind)) == lower(arg)) from = p.view;
    if (from < 0) return a_.print("CopyViewportToDetail Top, Front, Right or Perspective: into the selected details, or a new one"), true;
    viewToDetail(from);
    return true;
  }
  if (h == "copydetailtoviewport") {
    const ViewContext v = doc.view();
    ObjectPtr d = v.detail ? doc.get(v.detail) : nullptr;
    for (auto id : doc.selection())
      if (auto o = doc.get(id); !d && o && o->detail) d = o;
    if (!d && v.layout)
      if (auto on = layouts::detailsOn(doc, v.layout); on.size() == 1) d = on[0];
    if (!d) return a_.print("Select a detail on the page first, or go into it"), true;
    int to = -1;
    for (auto& p : a_.panes_)
      if (!arg.empty() && lower(render::viewName(a_.views_[std::size_t(p.view)].cam.kind)) == lower(arg)) to = p.view;
    if (!arg.empty() && to < 0) return a_.print("There is no view called " + arg), true;
    if (to < 0) to = App::modelView(modelView_) ? modelView_ : a_.panes_.front().view;
    storeActive(true);
    d = doc.get(d->id);
    ViewPanel& view = a_.views_[std::size_t(to)];
    const auto plane = view.cam.customCPlane;
    render::Camera cam = render::detailCamera(*d, modelBox());
    const layouts::Rect f = layouts::frameOf(*d);
    // All of the detail's frame shows, whatever the shape of the view.
    const double wide = view.size.y > 1 ? view.size.x / view.size.y : 1, asked = f.width() / std::max(f.height(), 1e-9);
    if (asked > wide && wide > 0) cam.orthoHeight *= asked / wide;
    cam.customCPlane = plane;
    a_.saveView(view);
    view.cam = cam;
    doc.setView({});
    a_.activeView_ = modelView_ = to;
    if (a_.maximized_ >= 0) a_.maximized_ = to;
    a_.print("The view now shows what the detail shows");
    return true;
  }
  if (h == "importlayout") {
    std::string p = arg.empty() ? openFileDialog("Import layouts from", {{AK_APP_NAME " and Rhino", {"ish", "akr", "3dm"}}}) : arg;
    if (p.empty()) return true;
    run([&] {
      auto other = std::make_unique<Document>();
      io::importFile(*other, p);
      if (other->state().layouts.empty()) throw GeometryError("that file has no layouts");
      importSel_.clear();
      for (auto& l : other->state().layouts) importSel_.insert(l.id);
      import_ = std::move(other);
      importPath_ = p;
    });
    return true;
  }
  return false;
}

// ================================================================ windows

bool LayoutsUi::sizeFields(double& w, double& h) {
  bool changed = false;
  const std::string now = layouts::pageSizeName(w, h);
  ImGui::SetNextItemWidth(150 * uiPx());
  if (ImGui::BeginCombo("Size", now.empty() ? "Custom" : now.c_str(), ImGuiComboFlags_HeightLarge)) {
    for (auto& s : layouts::pageSizes()) {
      char t[80];
      std::snprintf(t, sizeof t, "%s  (%g x %g mm)", s.name.c_str(), s.width, s.height);
      if (ImGui::Selectable(t, s.name == now)) {
        const bool tall = h > w;
        w = tall ? s.width : s.height, h = tall ? s.height : s.width;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  int way = h > w ? 1 : 0;
  if (ImGui::RadioButton("Landscape", &way, 0) && h > w) std::swap(w, h), changed = true;
  ImGui::SameLine();
  if (ImGui::RadioButton("Portrait", &way, 1) && w > h) std::swap(w, h), changed = true;
  double a = w / kUnitMm[unit_], b = h / kUnitMm[unit_];
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputDouble("Width", &a, 0, 0, "%.6g")) w = a * kUnitMm[unit_], changed = true;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputDouble("Height", &b, 0, 0, "%.6g")) h = b * kUnitMm[unit_], changed = true;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(70 * uiPx());
  ImGui::Combo("##unit", &unit_, kUnits, 3);
  return changed;
}

void LayoutsUi::newWindow() {
  if (std::exchange(front_, false)) ImGui::SetNextWindowFocus();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("New layout", &new_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
    if (ImGui::IsWindowAppearing()) {
      make_.name = layouts::freeName(a_.doc_);
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(220 * uiPx());
    bool go = ImGui::InputText("Name", &make_.name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    sizeFields(make_.width, make_.height);
    ImGui::SetNextItemWidth(90 * uiPx());
    ImGui::SliderInt("Details", &make_.details, 0, 4);
    if (make_.details >= 3) {
      int t = make_.thirdAngle ? 1 : 0;
      ImGui::SameLine();
      if (ImGui::RadioButton("First angle", &t, 0)) make_.thirdAngle = false;
      ImGui::SameLine();
      if (ImGui::RadioButton("Third angle", &t, 1)) make_.thirdAngle = true;
    }
    ImGui::Checkbox("Title block", &titleBlock_);
    ImGui::Spacing();
    go |= ImGui::Button("OK", {110 * uiPx(), 0});
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110 * uiPx(), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) new_ = false;
    if (go)
      run([&] {
        Transaction tx(a_.doc_, "New layout");
        LayoutId id = layouts::create(a_.doc_, make_);
        if (titleBlock_) layouts::addTitleBlock(a_.doc_, id);
        a_.doc_.setView({id, 0});
        a_.print("Layout " + make_.name + " made");
        new_ = false;
      });
  }
  ImGui::End();
}

void LayoutsUi::propertiesWindow() {
  Document& doc = a_.doc_;
  auto* l = doc.layout(propsFor_);
  if (!l) {
    props_ = false;
    return;
  }
  Layout n = *l;
  if (std::exchange(front_, false)) ImGui::SetNextWindowFocus();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Layout properties", &props_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
    static std::string name;
    static LayoutId of = 0;
    if (ImGui::IsWindowAppearing() || of != l->id) name = l->name, of = l->id;
    ImGui::SetNextItemWidth(220 * uiPx());
    ImGui::InputText("Name", &name);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      run([&] { layouts::rename(doc, of, name); });
      if (auto* now = doc.layout(of)) name = now->name;
    }
    if (l = doc.layout(of); !l) return ImGui::End();
    n = *l;
    bool changed = sizeFields(n.width, n.height);
    ImGui::SeparatorText("Margins, mm");
    auto margin = [&](const char* t, double& v) {
      ImGui::SetNextItemWidth(70 * uiPx());
      changed |= ImGui::InputDouble(t, &v, 0, 0, "%.6g");
      v = std::max(0.0, v);
    };
    margin("Left", n.marginLeft), ImGui::SameLine(), margin("Right", n.marginRight), ImGui::SameLine();
    margin("Top", n.marginTop), ImGui::SameLine(), margin("Bottom", n.marginBottom);
    ImGui::SetNextItemWidth(220 * uiPx());
    ImGui::InputText("Printer", &n.printer);
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    if (changed && n.width >= 10 && n.height >= 10 && n.width <= 20000 && n.height <= 20000 && !(n == *l)) {
      Transaction tx(doc, "Layout properties");
      doc.editState("Layout properties", [&](Document::State& s) {
        for (auto& x : s.layouts)
          if (x.id == n.id) x = n;
      });
      layouts::refreshTexts(doc);
      if (doc.view().layout == n.id) a_.views_[kPage].fitPending = true;
    }
    pageWords(of);
    ImGui::Spacing();
    if (ImGui::Button("Close", {110 * uiPx(), 0}) || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape))) props_ = false;
  }
  ImGui::End();
}

// The page's own words, which title blocks read: a key and a value on each row.
void LayoutsUi::pageWords(LayoutId id) {
  Document& doc = a_.doc_;
  const Layout* l = doc.layout(id);
  if (!l) return;
  static std::string key, value, editing, text;
  static LayoutId of = 0;
  if (of != id) of = id, key.clear(), value.clear(), editing.clear();
  ImGui::SeparatorText("Layout text");
  ImGui::PushID("words");
  const auto words = l->userText;                    // a copy: rows change it
  for (auto& [k, v] : words) {
    ImGui::PushID(k.c_str());
    std::string now = editing == k ? text : v;
    ImGui::SetNextItemWidth(220 * uiPx());
    ImGui::InputText(k.c_str(), &now);
    if (ImGui::IsItemActive()) editing = k, text = now;
    if (ImGui::IsItemDeactivatedAfterEdit() && !now.empty()) run([&] { layouts::setUserText(doc, {id}, {{k, now}}); });
    if (ImGui::IsItemDeactivated()) editing.clear();
    ImGui::SameLine(350 * uiPx());
    if (ImGui::SmallButton("x")) run([&] { layouts::setUserText(doc, {id}, {{k, ""}}); });
    ImGui::PopID();
  }
  ImGui::SetNextItemWidth(110 * uiPx());
  if (ImGui::BeginCombo("##key", key.empty() ? "Key" : key.c_str())) {
    for (auto& k : sheets::titleFields())
      if (!words.count(k) && ImGui::Selectable(k.c_str())) key = k;
    ImGui::InputTextWithHint("##own", "Your own", &key);
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(130 * uiPx());
  bool put = ImGui::InputTextWithHint("##value", "Value", &value, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  put |= ImGui::Button("Add");
  if (put && !key.empty() && !value.empty()) {
    run([&] { layouts::setUserText(doc, {id}, {{key, value}}); });
    key.clear(), value.clear();
  }
  ImGui::BeginDisabled(words.empty() || doc.state().layouts.size() < 2);
  if (ImGui::Button("Give to all layouts")) run([&] {
      std::vector<LayoutId> all;
      for (auto& x : doc.state().layouts) all.push_back(x.id);
      layouts::setUserText(doc, all, words);
    });
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Export CSV..."))
    if (std::string p = saveFileDialog("Text of the layouts", {{"CSV", {"csv"}}}, "layouts.csv"); !p.empty()) a_.runCommandLine("ExportLayoutUserText \"" + p + "\"");
  ImGui::SameLine();
  if (ImGui::Button("Import CSV..."))
    if (std::string p = openFileDialog("Text of the layouts", {{"CSV", {"csv"}}}); !p.empty()) a_.runCommandLine("ImportLayoutUserText \"" + p + "\"");
  ImGui::PopID();
}

void LayoutsUi::startRename(LayoutId id) {
  const Layout* l = a_.doc_.layout(id);
  if (!l) return;
  renaming_ = id, renameText_ = l->name, search_.clear();
  renameFocus_ = panel_ = front_ = panelFront_ = true;
}

void LayoutsUi::panel() {
  Document& doc = a_.doc_;
  std::erase_if(sel_, [&](LayoutId id) { return !doc.layout(id); });
  ImGui::SetNextWindowSize({520 * uiPx(), 320 * uiPx()}, ImGuiCond_FirstUseEver);
  if (std::exchange(front_, false)) ImGui::SetNextWindowFocus();
  if (!ImGui::Begin("Layouts", &panel_, ImGuiWindowFlags_NoCollapse)) return ImGui::End();
  panelAt_ = ImGui::GetFrameCount();
  if (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))
    panelFront_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const LayoutId open = doc.view().layout;
  const bool any = !sel_.empty();
  auto each = [&](auto f) {
    Transaction tx(doc, "Layouts");
    for (auto id : std::vector<LayoutId>(sel_.begin(), sel_.end())) f(id);
  };
  if (ImGui::Button("New")) new_ = front_ = true;
  ImGui::SameLine();
  ImGui::BeginDisabled(!any);
  if (ImGui::Button("Duplicate")) run([&] { each([&](LayoutId id) { layouts::copy(doc, id); }); });
  ImGui::SameLine();
  if (ImGui::Button("Delete")) run([&] { each([&](LayoutId id) { layouts::remove(doc, id); }); });
  ImGui::SameLine();
  if (ImGui::Button("Up")) run([&] { layouts::move(doc, sel_, -1); });
  ImGui::SameLine();
  if (ImGui::Button("Down")) run([&] { layouts::move(doc, sel_, 1); });
  ImGui::SameLine();
  if (ImGui::Button("Properties")) propsFor_ = *sel_.begin(), props_ = front_ = true;
  ImGui::SameLine();
  if (ImGui::Button("Print")) openPrint(), chosen_ = sel_, which_ = 2;
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Import")) command("ImportLayout");
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##search", "Search layouts", &search_);
  if (ImGui::BeginTable("layouts", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 22 * uiPx());
    ImGui::TableSetupColumn("No.", ImGuiTableColumnFlags_WidthFixed, 32 * uiPx());
    ImGui::TableSetupColumn("Layout");
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 130 * uiPx());
    ImGui::TableHeadersRow();
    const auto pages = doc.state().layouts;           // a copy: rows can change the list
    int number = 0;
    for (auto& l : pages) {
      ++number;
      if (!search_.empty() && !layers::matches(l.name, search_)) continue;
      ImGui::PushID(int(l.id));
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (l.id == open) {                             // a tick, drawn: the font may have none
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float s = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddLine({c.x + s * 0.2f, c.y + s * 0.55f}, {c.x + s * 0.42f, c.y + s * 0.8f}, IM_COL32(120, 210, 90, 255), 2 * uiPx());
        dl->AddLine({c.x + s * 0.42f, c.y + s * 0.8f}, {c.x + s * 0.85f, c.y + s * 0.25f}, IM_COL32(120, 210, 90, 255), 2 * uiPx());
      }
      ImGui::TableNextColumn();
      ImGui::Text("%d", number);
      ImGui::TableNextColumn();
      if (renaming_ == l.id) {
        if (std::exchange(renameFocus_, false)) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        bool done = ImGui::InputText("##name", &renameText_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) renaming_ = 0;
        else if (done || ImGui::IsItemDeactivated()) {
          renaming_ = 0;
          run([&] { layouts::rename(doc, l.id, renameText_); });
        }
      } else {
        if (ImGui::Selectable(l.name.c_str(), sel_.count(l.id) > 0, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
          ImGuiIO& io = ImGui::GetIO();
          if (ImGui::IsMouseDoubleClicked(0)) doc.setView({l.id, 0});
          if (io.KeyShift && anchor_) {
            bool in = false;
            sel_.clear();
            for (auto& x : pages) {
              const bool end = x.id == l.id || x.id == anchor_;
              if (end || in) sel_.insert(x.id);
              if (end && l.id != anchor_) in = !in;
            }
          } else if (io.KeyCtrl) {
            if (!sel_.erase(l.id)) sel_.insert(l.id);
            anchor_ = l.id;
          } else {
            sel_ = {l.id}, anchor_ = l.id;
          }
        }
        dragPage(l.id, true);
        if (ImGui::BeginPopupContextItem("row")) {
          if (!sel_.count(l.id)) sel_ = {l.id}, anchor_ = l.id;
          inPanel_ = true;
          layoutMenu(l.id);
          inPanel_ = false;
          ImGui::EndPopup();
        }
      }
      ImGui::TableNextColumn();
      const std::string sz = layouts::pageSizeName(l.width, l.height);
      if (sz.empty()) ImGui::Text("%g x %g mm", l.width, l.height);
      else ImGui::Text("%s %s", sz.c_str(), l.width >= l.height ? "landscape" : "portrait");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  // The panel's own keys, when it was clicked last.
  if (inFront() && !renaming_ && !ImGui::GetIO().WantTextInput && !ImGui::GetCurrentContext()->OpenPopupStack.Size) {
    const auto& pages = doc.state().layouts;
    auto at = std::find_if(pages.begin(), pages.end(), [&](auto& l) { return l.id == anchor_; });
    if (ImGui::IsKeyPressed(ImGuiKey_F2) && any) startRename(*sel_.begin());
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete) && any) run([&] { each([&](LayoutId id) { layouts::remove(doc, id); }); });
    else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && at != pages.end() && at != pages.begin()) anchor_ = (--at)->id, sel_ = {anchor_};
    else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && at != pages.end() && at + 1 != pages.end()) anchor_ = (++at)->id, sel_ = {anchor_};
    else if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A)) for (auto& l : pages) sel_.insert(l.id);
  }
  ImGui::End();
}

bool LayoutsUi::inFront() const {
  if (!panel_ || !panelFront_ || ImGui::GetFrameCount() - panelAt_ > 1) return false;
  if (renaming_ || ImGui::GetIO().KeyCtrl) return true;
  for (ImWchar c : ImGui::GetIO().InputQueueCharacters)
    if (c > 32) return false;
  return true;
}

bool LayoutsUi::takesKeys() const {
  if (!inFront()) return false;
  if (renaming_) return true;
  for (auto k : {ImGuiKey_F2, ImGuiKey_Delete, ImGuiKey_UpArrow, ImGuiKey_DownArrow})
    if (ImGui::IsKeyPressed(k)) return true;
  return ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A);
}

void LayoutsUi::windows() {
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);   // white boxes on nearly white windows
  if (panel_) panel();
  if (new_) newWindow();
  if (props_) propertiesWindow();
  if (a_.draft_->takeListAsked()) openPrint(), which_ = 4;   // asked from the 2D screen
  if (print_) printWindow();
  {
    std::string t;
    double w = 0, h = 0;
    if (templates_.draw(t, w, h))
      run([&] {
        const auto templ = sheets::templates::find(t);
        Transaction tx(a_.doc_, "New sheet");
        const LayoutId id = sheets::templates::newPage(a_.doc_, templ, w, h, templates_.name, templates_.drawing ? "Top" : "", templates_.margin);
        std::map<std::string, std::string> words;
        for (auto& [k, v] : templates_.words)
          if (!v.empty()) words[k] = v;
        layouts::setUserText(a_.doc_, {id}, words);
        a_.doc_.setView({id, 0});
      });
  }
  ImGui::PopStyleVar();
  if (picking_) pickArea();
  if (import_) {
    bool open = true;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::Begin("Import layouts", &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
      ImGui::TextUnformatted(fileName(importPath_).c_str());
      if (ImGui::SmallButton("All"))
        for (auto& l : import_->state().layouts) importSel_.insert(l.id);
      ImGui::SameLine();
      if (ImGui::SmallButton("None")) importSel_.clear();
      for (auto& l : import_->state().layouts) {
        bool on = importSel_.count(l.id) > 0;
        if (ImGui::Checkbox((l.name + "##" + std::to_string(l.id)).c_str(), &on)) on ? (void)importSel_.insert(l.id) : (void)importSel_.erase(l.id);
      }
      ImGui::BeginDisabled(importSel_.empty());
      if (ImGui::Button("Import", {110 * uiPx(), 0})) {
        run([&] { a_.print("Imported " + std::to_string(layouts::importFrom(a_.doc_, *import_, {importSel_.begin(), importSel_.end()})) + " layouts"); });
        open = false;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Cancel", {110 * uiPx(), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) open = false;
    }
    ImGui::End();
    if (!open) import_.reset();
  }
}

// ================================================================ printing

// ================================================================ a detail in the Properties panel

void LayoutsUi::detailProperties(ObjectId id) {
  Document& doc = a_.doc_;
  auto o = doc.get(id);
  if (!o || !o->detail) return;
  const DetailView& d = *o->detail;
  auto edit = [&](const char* label, auto f) { run([&] { layouts::editDetail(doc, id, label, f); }); };
  ImGui::SeparatorText("Detail");
  static std::string title;
  static ObjectId of = 0;
  static bool typing = false;
  if (of != id || !typing) title = d.title, of = id;
  ImGui::InputText("Title", &title);
  typing = ImGui::IsItemActive();
  if (ImGui::IsItemDeactivatedAfterEdit()) edit("Detail title", [&](DetailView& v) { v.title = title; });
  bool locked = d.locked;
  if (ImGui::Checkbox("Locked", &locked)) edit("Lock detail", [&](DetailView& v) { v.locked = locked; });
  if (ImGui::BeginCombo("Display", d.display.c_str())) {
    for (auto* m : kModes)
      if (ImGui::Selectable(m, d.display == m)) edit("Detail display", [&](DetailView& v) { v.display = m; });
    ImGui::EndCombo();
  }
  ImGui::BeginDisabled(d.locked);
  if (ImGui::BeginCombo("View", (d.kind == "Perspective" && d.parallel ? "Turned, parallel" : d.kind).c_str())) {
    for (auto* m : kViews)
      if (ImGui::Selectable(m, d.kind == m)) a_.runCommandLine("DetailProjection #" + std::to_string(id) + " enter " + m);
    ImGui::EndCombo();
  }
  if (d.isParallel()) {
    // __ mm on layout = __ mm in model, and the scale as people say it.
    static double page = 1, model = 1;
    static ObjectId scaleOf = 0;
    static double shown = 0;
    if (scaleOf != id || shown != d.scale) {
      scaleOf = id, shown = d.scale;
      const double ratio = d.scale * unitToMm(a_.doc_.state().units);
      page = ratio >= 1 ? 1 : 1 / ratio, model = d.scale * page;
    }
    bool set = false;
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("mm on layout  =", &page, 0, 0, "%.6g");
    set |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble((std::string(unitName(a_.doc_.state().units)) + " in model").c_str(), &model, 0, 0, "%.6g");
    set |= ImGui::IsItemDeactivatedAfterEdit();
    if (set && page > 0 && model > 0) {
      const double k = model / page;
      edit("Detail scale", [&](DetailView& v) { v.scale = k; });
      shown = k;
    }
    const double unitMm = unitToMm(a_.doc_.state().units);
    if (ImGui::BeginCombo("Scale", layouts::scaleText(d, unitMm).c_str(), ImGuiComboFlags_HeightLarge)) {
      for (auto* list : {&layouts::metricScales(), &layouts::imperialScales()}) {
        if (list != &layouts::metricScales()) ImGui::Separator();
        for (auto& k : *list)
          if (ImGui::Selectable(k.name.c_str(), std::abs(k.ratio / unitMm - d.scale) < 1e-9 * d.scale)) edit("Detail scale", [&](DetailView& v) { v.scale = k.ratio / unitMm; });
      }
      ImGui::EndCombo();
    }
    static std::string typed;
    ImGui::SetNextItemWidth(110 * uiPx());
    if (ImGui::InputTextWithHint("Other scale", "1:35 or 1/4\"=1'", &typed, ImGuiInputTextFlags_EnterReturnsTrue)) {
      if (const double k = layouts::readScale(typed); k > 0) edit("Detail scale", [&](DetailView& v) { v.scale = k / unitMm; }), typed.clear();
      else a_.print("Type a scale as 1:35, 2:1 or 1/4\"=1'-0\"");
    }
  } else {
    ImGui::TextDisabled("A perspective has no scale.");
  }
  // The camera in numbers.
  if (ImGui::TreeNode("Camera")) {
    auto number = [&](const char* t, double now, auto put) {
      static ImGuiID which = 0;
      static double typed = 0;
      const ImGuiID me = ImGui::GetID(t);
      double v = which == me ? typed : now;
      ImGui::SetNextItemWidth(90 * uiPx());
      ImGui::InputDouble(t, &v, 0, 0, "%.6g");
      if (ImGui::IsItemActive()) which = me, typed = v;
      if (ImGui::IsItemDeactivatedAfterEdit() && std::isfinite(v)) edit("Detail view", [&](DetailView& d) { put(d, v); });
      if (ImGui::IsItemDeactivated()) which = 0;
    };
    number("Turned, degrees", d.roll, [](DetailView& v, double x) { v.roll = std::remainder(x, 360.0); });
    if (!d.isParallel()) {
      number("Lens, mm", 12 / std::tan(d.fov * 3.14159265358979 / 360), [](DetailView& v, double x) { v.fov = std::clamp(2 * std::atan(12 / std::max(x, 1.0)) * 180 / 3.14159265358979, 1.0, 150.0); });
      number("Eye to target", d.distance, [](DetailView& v, double x) { v.distance = std::max(x, 1e-6); });
    }
    number("Target x", d.target.x, [](DetailView& v, double x) { v.target.x = x; });
    number("Target y", d.target.y, [](DetailView& v, double x) { v.target.y = x; });
    number("Target z", d.target.z, [](DetailView& v, double x) { v.target.z = x; });
    ImGui::TreePop();
  }
  ImGui::EndDisabled();
  // The frame: place and size on the page.
  layouts::Rect f = layouts::frameOf(*o);
  double x = f.x0, y = f.y0, w = f.width(), h = f.height();
  bool moved = false;
  auto field = [&](const char* t, double& v) {
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble(t, &v, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::IsItemDeactivatedAfterEdit()) moved = true;
  };
  field("Left", x), ImGui::SameLine(), field("Bottom", y);
  field("Width", w), ImGui::SameLine(), field("Height", h);
  if (moved && w >= 1 && h >= 1) {
    Object n = *o;
    n.shape = layouts::frameShape({x, y, x + w, y + h});
    run([&] { doc.replace(id, n); });
  }
  if (!d.hidden.empty()) ImGui::TextDisabled("%zu object(s) hidden in this detail", d.hidden.size());
  if (ImGui::Button("Work inside it", {-1, 0})) doc.setView({o->space, id});
}

}  // namespace ak::app
