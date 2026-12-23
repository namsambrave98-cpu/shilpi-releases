#include "layout_view.hpp"

#include "app.hpp"
#include "file_dialog.hpp"
#include "layers_panel.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/sheets.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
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

template <class F>
void LayoutsUi::run(F f) {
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
    for (auto& [id, e] : a_.cache_.entries())
      if (auto o = a_.doc_.get(id); o && o->space == 0 && e.mesh) modelBox_.add(e.mesh->box);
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
    a_.activeView_ = v.layout ? kPage : modelView_ < 4 ? modelView_ : 3;
    if (v.layout) a_.views_[kPage].fitPending = true;
    a_.gumball_.active = Gumball::None;
    last_ = v.layout;
  }
  if (!v.layout) {
    if (a_.activeView_ >= 4) a_.activeView_ = 3;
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
    v.opt.printDisplay = old.printDisplay, v.opt.linetypes = old.linetypes, v.opt.showHidden = old.showHidden;
  } else {
    v.opt.view = {};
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
  return t + "  " + layouts::scaleText(d) + (d.locked ? "  locked" : "");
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
  dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 255));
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
                fw, fh, int(a_.printDisplay_), int(a_.linetypeDisplay_));
  if (s.key != key) {                                // drawing every detail every frame would be slow
    s.key = key;
    render::DisplayOptions opt = render::detailOptions(a_.doc_, o, pixelsPerMm() * fb);
    opt.printDisplay = a_.printDisplay_, opt.linetypes = a_.linetypeDisplay_;
    s.vr->resize(w, h);
    s.vr->render(a_.doc_, cam, opt);
  }
  dl->AddImage(ImTextureRef(ImTextureID(s.vr->colorView())), p, q, {0, 0}, {s.vr->uvRight(), s.vr->uvBottom()});
  // Texts and dimensions of the model, as the views draw them.
  dl->PushClipRect(p, q, true);
  ImFont* font = ImGui::GetFont();
  for (auto& [id, t] : a_.doc_.state().objects) {
    if (t->space != 0 || !t->annotation || t->annotation->display.empty() || !a_.doc_.isVisible(*t, {o.space, o.id})) continue;
    const Annotation& n = *t->annotation;
    const Vec3 up = n.plane.normal().cross(n.textDir).normalized();
    double bx, by, rx, ry, ux, uy;
    if (!layouts::toPage(o, n.textPoint, bx, by) || !layouts::toPage(o, n.textPoint + n.textDir * n.height, rx, ry) ||
        !layouts::toPage(o, n.textPoint + up * n.height, ux, uy))
      continue;
    const float size = float(std::hypot(ux - bx, uy - by) * pixelsPerMm());
    if (size < 3) continue;
    const float ang = float(-std::atan2(ry - by, rx - bx));
    const ImVec2 c = toScreen(bx, by), ts = font->CalcTextSizeA(size, FLT_MAX, 0, n.display.c_str());
    const int v0 = dl->VtxBuffer.Size;
    dl->AddText(font, size, {c.x - ts.x / 2, c.y - size * 0.82f}, im(a_.doc_.displayColor(*t, {o.space, o.id})), n.display.c_str());
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
      ImVec2& x = dl->VtxBuffer[i].pos;
      const float dx = x.x - c.x, dy = x.y - c.y;
      x = {c.x + dx * std::cos(ang) - dy * std::sin(ang), c.y + dx * std::sin(ang) + dy * std::cos(ang)};
    }
  }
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
  a_.doc_.setView({c.layout, o->id});                // snap to what this detail shows
  SnapResult found;
  run([&] { found = snap(a_.doc_, a_.cache_, cam, (r.origin.x - f.x0) * k, (f.y1 - r.origin.y) * k, f.width() * k, f.height() * k, s); });
  a_.doc_.setView(c);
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
  ImGui::Begin("##viewtabs", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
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
  for (int i = 0; i < 4; ++i) {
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

void LayoutsUi::layoutMenu(LayoutId id) {
  Document& doc = a_.doc_;
  if (!doc.layout(id)) return;
  if (ImGui::MenuItem("Set current")) doc.setView({id, 0});
  ImGui::Separator();
  if (ImGui::MenuItem("New layout...")) new_ = front_ = true;
  if (ImGui::MenuItem("Duplicate")) run([&] { doc.setView({layouts::copy(doc, id), 0}); });
  if (ImGui::MenuItem("Delete")) run([&] { layouts::remove(doc, id); });
  if (ImGui::MenuItem("Rename", "F2")) startRename(id);
  ImGui::Separator();
  if (ImGui::MenuItem("Move left")) layouts::move(doc, id, -1);
  if (ImGui::MenuItem("Move right")) layouts::move(doc, id, 1);
  ImGui::Separator();
  if (ImGui::MenuItem("New detail")) {
    doc.setView({id, 0});
    a_.startCommand("Detail");
  }
  if (ImGui::MenuItem("Print...")) doc.setView({id, 0}), which_ = 0, print_ = front_ = true;
  if (ImGui::MenuItem("Properties...")) propsFor_ = id, props_ = front_ = true;
}

void LayoutsUi::menu() {
  if (!ImGui::BeginMenu("Layout")) return;
  Document& doc = a_.doc_;
  const ViewContext v = doc.view();
  const bool page = v.layout != 0;
  if (ImGui::MenuItem("New layout...")) new_ = front_ = true;
  if (ImGui::MenuItem("Layouts panel")) panel_ = front_ = true;
  if (ImGui::MenuItem("Copy layout", nullptr, false, page)) a_.runCommandLine("CopyLayout - -");
  if (ImGui::MenuItem("Layout properties...", nullptr, false, page)) propsFor_ = v.layout, props_ = front_ = true;
  if (ImGui::MenuItem("Import layouts...")) command("ImportLayout");
  ImGui::Separator();
  if (ImGui::MenuItem("Add detail", nullptr, false, page && !v.detail)) a_.startCommand("Detail");
  const bool dets = !doc.selection().empty() && std::all_of(doc.selection().begin(), doc.selection().end(), [&](ObjectId id) {
    auto o = doc.get(id);
    return o && o->detail;
  });
  if (ImGui::MenuItem("Detail scale", nullptr, false, dets)) a_.startCommand("DetailScale");
  if (ImGui::MenuItem("Lock detail", nullptr, false, dets)) a_.startCommand("DetailLock");
  if (ImGui::MenuItem("Unlock detail", nullptr, false, dets)) a_.startCommand("DetailUnlock");
  ImGui::Separator();
  if (ImGui::MenuItem("Hide in detail", nullptr, false, v.detail != 0)) a_.startCommand("HideInDetail");
  if (ImGui::MenuItem("Show in detail", nullptr, false, v.detail != 0)) a_.startCommand("ShowInDetail");
  if (ImGui::MenuItem("Hide layers in detail", nullptr, false, v.detail != 0)) a_.startCommand("HideLayersInDetail");
  if (ImGui::MenuItem("Show layers in detail", nullptr, false, v.detail != 0)) a_.runCommandLine("ShowLayersInDetail *");
  if (ImGui::MenuItem("Change space", nullptr, false, page)) a_.startCommand("ChangeSpace");
  if (ImGui::MenuItem("Back to the page", nullptr, false, v.detail != 0)) enter(0);
  ImGui::Separator();
  if (ImGui::MenuItem("Print display", nullptr, a_.printDisplay_)) a_.runCommandLine("PrintDisplay");
  if (ImGui::MenuItem("Print...", "Ctrl+P")) print_ = front_ = true;
  ImGui::EndMenu();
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
  if (h == "print" && arg.empty()) return print_ = front_ = true;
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
  if (h == "importlayout") {
    std::string p = arg.empty() ? openFileDialog("Import layouts from", {{"Akriti and Rhino", {"akr", "3dm"}}}) : arg;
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
    if (make_.details == 4) {
      int t = make_.thirdAngle ? 1 : 0;
      ImGui::SameLine();
      if (ImGui::RadioButton("First angle", &t, 0)) make_.thirdAngle = false;
      ImGui::SameLine();
      if (ImGui::RadioButton("Third angle", &t, 1)) make_.thirdAngle = true;
    }
    ImGui::Spacing();
    go |= ImGui::Button("OK", {110 * uiPx(), 0});
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110 * uiPx(), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) new_ = false;
    if (go)
      run([&] {
        LayoutId id = layouts::create(a_.doc_, make_);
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
    if (changed && n.width >= 10 && n.height >= 10 && !(n == *l)) {
      doc.editState("Layout properties", [&](Document::State& s) {
        for (auto& x : s.layouts)
          if (x.id == n.id) x = n;
      });
      if (doc.view().layout == n.id) a_.views_[kPage].fitPending = true;
    }
    ImGui::Spacing();
    if (ImGui::Button("Close", {110 * uiPx(), 0}) || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape))) props_ = false;
  }
  ImGui::End();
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
  if (ImGui::Button("Up")) each([&](LayoutId id) { layouts::move(doc, id, -1); });
  ImGui::SameLine();
  if (ImGui::Button("Down")) each([&](LayoutId id) { layouts::move(doc, id, 1); });
  ImGui::SameLine();
  if (ImGui::Button("Properties")) propsFor_ = *sel_.begin(), props_ = front_ = true;
  ImGui::SameLine();
  if (ImGui::Button("Print")) chosen_ = sel_, which_ = 2, print_ = front_ = true;
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Import")) command("ImportLayout");
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##search", "Search layouts", &search_);
  if (ImGui::BeginTable("layouts", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 22 * uiPx());
    ImGui::TableSetupColumn("Layout");
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 130 * uiPx());
    ImGui::TableHeadersRow();
    const auto pages = doc.state().layouts;           // a copy: rows can change the list
    for (auto& l : pages) {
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
        if (ImGui::BeginPopupContextItem("row")) {
          if (!sel_.count(l.id)) sel_ = {l.id}, anchor_ = l.id;
          layoutMenu(l.id);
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
  if (panel_) panel();
  if (new_) newWindow();
  if (props_) propertiesWindow();
  if (print_) printWindow();
  if (import_) {
    bool open = true;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::Begin("Import layouts", &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
      ImGui::TextUnformatted(fileName(importPath_).c_str());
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

void LayoutsUi::preview(const layouts::Page& p, ImVec2 at, float k) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto pt = [&](const layouts::P2& q) { return ImVec2(at.x + float(q[0]) * k, at.y + float(p.height - q[1]) * k); };
  dl->AddRectFilled(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, IM_COL32(255, 255, 255, 255));
  dl->PushClipRect(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, true);
  for (auto& g : p.groups) {
    if (g.clip) dl->PushClipRect(pt({g.clip->x0, g.clip->y1}), pt({g.clip->x1, g.clip->y0}), true);
    for (auto& i : g.items) {
      const ImU32 c = im(i.pen.color);
      if (i.kind == layouts::Item::Stroke) {
        const float w = std::max(1.f, float(i.pen.width) * k);
        for (auto& path : i.paths) {
          std::vector<std::vector<Vec3>> parts;
          std::vector<Vec3> line;
          for (auto& q : path) line.push_back({q[0], q[1], 0});
          if (!i.dashes.empty() && k * i.dashes[0] > 1.5) parts = dashPath(line, i.dashes, 1);
          else parts = {line};
          for (auto& part : parts) {
            std::vector<ImVec2> q;
            for (auto& v : part) q.push_back(pt({v.x, v.y}));
            dl->AddPolyline(q.data(), int(q.size()), c, w);
          }
        }
      } else if (i.kind == layouts::Item::Fill) {
        std::vector<std::vector<draft::P2>> loops;
        for (auto& l : i.paths) {
          loops.emplace_back();
          for (auto& q : l) loops.back().push_back({q[0], q[1]});
        }
        for (auto& f : draft::fillPieces(loops, false))
          dl->AddQuadFilled(pt({f[0].x, f[0].y}), pt({f[1].x, f[1].y}), pt({f[2].x, f[2].y}), pt({f[3].x, f[3].y}), c);
      } else if (i.kind == layouts::Item::Text) {
        const float size = float(i.height) * k * 1.35f, ang = float(-i.angleDeg * 3.14159265358979 / 180);
        const ImVec2 b = pt(i.at), ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, i.text.c_str());
        const int v0 = dl->VtxBuffer.Size;
        dl->AddText(ImGui::GetFont(), size, {b.x - ts.x / 2, b.y - size * 0.82f}, c, i.text.c_str());
        for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
          ImVec2& x = dl->VtxBuffer[v].pos;
          const float dx = x.x - b.x, dy = x.y - b.y;
          x = {b.x + dx * std::cos(ang) - dy * std::sin(ang), b.y + dx * std::sin(ang) + dy * std::cos(ang)};
        }
      } else if (i.rgb && i.pxW > 0) {
        // A coarse picture of the picture: one square for every few pixels.
        const int step = std::max(1, i.pxW / 160);
        const float dx = float(i.w) * k * step / i.pxW, dy = float(i.h) * k * step / i.pxH;
        const ImVec2 o = pt({i.at[0], i.at[1] + i.h});
        for (int y = 0; y < i.pxH; y += step)
          for (int x = 0; x < i.pxW; x += step) {
            const std::uint8_t* s = &(*i.rgb)[(std::size_t(y) * i.pxW + x) * 3];
            if (s[0] > 250 && s[1] > 250 && s[2] > 250) continue;
            const ImVec2 q{o.x + dx * float(x / step), o.y + dy * float(y / step)};
            dl->AddRectFilled(q, {q.x + dx + 0.5f, q.y + dy + 0.5f}, IM_COL32(s[0], s[1], s[2], 255));
          }
      }
    }
    if (g.clip) dl->PopClipRect();
  }
  dl->PopClipRect();
}

void LayoutsUi::doPrint() {
  Document& doc = a_.doc_;
  std::vector<LayoutId> which;
  if (which_ == 0) which = {doc.view().layout ? doc.view().layout : doc.state().layouts[0].id};
  if (which_ == 2) which.assign(chosen_.begin(), chosen_.end());
  std::string base = a_.currentPath_.empty() ? "Layouts" : fileName(a_.currentPath_);
  base = base.substr(0, base.rfind('.'));
  std::string path = saveFileDialog("Print to PDF", {{"PDF", {"pdf"}}}, base + ".pdf");
  if (path.empty()) {
    if (!nativeDialogsAvailable()) a_.print("No file window on this system; type -Print <file.pdf> instead");
    return;
  }
  if (path.size() < 4 || lower(path.substr(path.size() - 4)) != ".pdf") path += ".pdf";
  run([&] {
    layouts::PrintOptions o = opt_;
    if (ownDefault_) o.defaultWidth = defaultWidth_;
    layouts::exportPdf(doc, which, path, o);
    const std::size_t n = which.empty() ? doc.state().layouts.size() : which.size();
    a_.print("Printed " + std::to_string(n) + (n == 1 ? " page to " : " pages to ") + path);
    print_ = false;
  });
}

void LayoutsUi::printWindow() {
  Document& doc = a_.doc_;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({920 * uiPx(), 620 * uiPx()}, ImGuiCond_Appearing);
  if (std::exchange(front_, false)) ImGui::SetNextWindowFocus();
  if (!ImGui::Begin("Print", &print_, ImGuiWindowFlags_NoCollapse)) return ImGui::End();
  const auto& all = doc.state().layouts;
  if (all.empty()) {
    ImGui::TextWrapped("There is nothing to print yet. A layout is a page with details that show the model to scale.");
    if (ImGui::Button("New layout...")) new_ = front_ = true, print_ = false;
    return ImGui::End();
  }
  ImGui::BeginChild("options", {300 * uiPx(), 0});
  ImGui::SeparatorText("Pages");
  ImGui::RadioButton("The open layout", &which_, 0);
  ImGui::RadioButton("All layouts", &which_, 1);
  ImGui::RadioButton("Chosen layouts", &which_, 2);
  if (which_ == 2)
    for (auto& l : all) {
      bool on = chosen_.count(l.id) > 0;
      ImGui::Indent();
      if (ImGui::Checkbox((l.name + "##c" + std::to_string(l.id)).c_str(), &on)) on ? (void)chosen_.insert(l.id) : (void)chosen_.erase(l.id);
      ImGui::Unindent();
    }
  std::vector<LayoutId> pages;
  for (auto& l : all)
    if (which_ == 1 || (which_ == 2 && chosen_.count(l.id)) || (which_ == 0 && l.id == (doc.view().layout ? doc.view().layout : all[0].id)))
      pages.push_back(l.id);
  previewAt_ = std::clamp(previewAt_, 0, std::max(0, int(pages.size()) - 1));

  ImGui::SeparatorText("Destination");
  ImGui::TextUnformatted("PDF, at true size (1:1)");
  int vector = opt_.vector ? 0 : 1;
  if (ImGui::RadioButton("Vector", &vector, 0)) opt_.vector = true;
  ImGui::SameLine();
  if (ImGui::RadioButton("Raster", &vector, 1)) opt_.vector = false;
  int dpi = int(opt_.dpi);
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputInt("dots per inch", &dpi, 0)) opt_.dpi = std::clamp(dpi, 72, 1200);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("For shaded and rendered details, and for everything in Raster");
  int color = int(opt_.color);
  ImGui::SetNextItemWidth(160 * uiPx());
  if (ImGui::Combo("Colour", &color, "Print colour\0Display colour\0Black and white\0")) opt_.color = layouts::ColorMode(color);

  ImGui::SeparatorText("Linetypes and line widths");
  ImGui::Checkbox("Print linetypes", &opt_.linetypes);
  float by = float(opt_.widthScale);
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputFloat("times every line width", &by, 0, 0, "%.3g")) opt_.widthScale = std::clamp(double(by), 0.01, 100.0);
  ImGui::Checkbox("Own default width", &ownDefault_);
  if (ownDefault_) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("mm", &defaultWidth_, 0, 0, "%.3g");
    defaultWidth_ = std::clamp(defaultWidth_, 0.01, 10.0);
  }
  ImGui::SeparatorText("Visibility");
  ImGui::Checkbox("Locked objects", &opt_.lockedObjects);
  ImGui::Checkbox("Selected objects only", &opt_.onlySelected);
  ImGui::Checkbox("Margins", &opt_.margins);
  ImGui::Checkbox("Keep layers in the PDF", &opt_.pdfLayers);
  ImGui::Spacing();
  ImGui::BeginDisabled(pages.empty());
  const bool go = ImGui::Button("Print", {110 * uiPx(), 0});
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Close", {110 * uiPx(), 0})) print_ = false;
  if (!printNote_.empty()) ImGui::TextWrapped("%s", printNote_.c_str());
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("preview", {0, 0}, ImGuiChildFlags_Borders);
  if (!pages.empty()) {
    if (pages.size() > 1) {
      if (ImGui::ArrowButton("##prev", ImGuiDir_Left) && previewAt_ > 0) --previewAt_;
      ImGui::SameLine();
      if (ImGui::ArrowButton("##next", ImGuiDir_Right) && previewAt_ + 1 < int(pages.size())) ++previewAt_;
      ImGui::SameLine();
      ImGui::Text("%s, %d of %zu", doc.layout(pages[std::size_t(previewAt_)])->name.c_str(), previewAt_ + 1, pages.size());
    }
    const LayoutId id = pages[std::size_t(previewAt_)];
    char key[200];
    std::snprintf(key, sizeof key, "%u %llu %d %d %d %d %d %d %g %g", id, (unsigned long long)doc.changeCounter(), int(opt_.color), int(opt_.vector),
                  int(opt_.linetypes), int(opt_.lockedObjects), int(opt_.onlySelected), int(opt_.margins), opt_.widthScale,
                  ownDefault_ ? defaultWidth_ : 0.0);
    if (previewKey_ != key) {
      previewKey_ = key;
      run([&] {
        layouts::PrintOptions o = opt_;
        o.dpi = 60;                                   // enough for a preview
        if (ownDefault_) o.defaultWidth = defaultWidth_;
        preview_ = layouts::draw(doc, id, o);
        printNote_.clear();
        for (auto& g : preview_->groups)
          if (!g.note.empty()) printNote_ = "Note: " + g.note;
      });
    }
    if (preview_) {
      const ImVec2 room = ImGui::GetContentRegionAvail(), at = ImGui::GetCursorScreenPos();
      const float k = float(std::min(room.x / preview_->width, room.y / preview_->height));
      preview(*preview_, {at.x + (room.x - float(preview_->width) * k) / 2, at.y + (room.y - float(preview_->height) * k) / 2}, k);
    }
  }
  ImGui::EndChild();
  ImGui::End();
  if (go) doPrint();
}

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
      page = d.scale >= 1 ? 1 : 1 / d.scale, model = d.scale >= 1 ? d.scale : 1;
    }
    bool set = false;
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("mm on layout  =", &page, 0, 0, "%.6g");
    set |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("mm in model", &model, 0, 0, "%.6g");
    set |= ImGui::IsItemDeactivatedAfterEdit();
    if (set && page > 0 && model > 0) {
      const double k = model / page;
      edit("Detail scale", [&](DetailView& v) { v.scale = k; });
      shown = k;
    }
    if (ImGui::BeginCombo("Scale", layouts::scaleText(d).c_str(), ImGuiComboFlags_HeightLarge)) {
      for (double k : {0.1, 0.2, 0.5, 1.0, 2.0, 2.5, 5.0, 10.0, 20.0, 25.0, 50.0, 75.0, 100.0, 200.0, 250.0, 500.0, 1000.0}) {
        DetailView t = d;
        t.scale = k;
        if (ImGui::Selectable(layouts::scaleText(t).c_str(), std::abs(k - d.scale) < 1e-9 * k)) edit("Detail scale", [&](DetailView& v) { v.scale = k; });
      }
      ImGui::EndCombo();
    }
  } else {
    ImGui::TextDisabled("A perspective has no scale.");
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
