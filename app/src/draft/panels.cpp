// Windows of the Draft persona: properties, layers, styles, settings, small dialogs.
#include "ui.hpp"

#include "icons.hpp"

#include "../file_dialog.hpp"

#include <akriti/draft/pdf.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/version.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

using namespace ak::draft;

namespace {
constexpr ImU32 kInk = IM_COL32(222, 227, 233, 255), kDim = IM_COL32(150, 158, 168, 255), kAccent = IM_COL32(86, 170, 255, 255);
const int kWeights[] = {-3, 0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90, 100, 106, 120, 140, 158, 200, 211};
std::string weightName(int w) {
  if (w == kLwByLayer) return "ByLayer";
  if (w == kLwByBlock) return "ByBlock";
  if (w == kLwDefault) return "Default";
  char b[24];
  std::snprintf(b, sizeof b, "%.2f mm", w / 100.0);
  return b;
}
ImU32 ink(std::uint32_t rgb) { return IM_COL32(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255, 255); }
std::uint32_t rgbOf(int index, const std::optional<std::uint32_t>& c) { return c ? *c : index == 7 ? 0xFFFFFF : indexColor(index); }
const char* kind(EType t) {
  switch (t) {
    case EType::Point: return "Point"; case EType::Line: return "Line"; case EType::XLine: return "Construction line"; case EType::Ray: return "Ray"; case EType::Circle: return "Circle";
    case EType::Arc: return "Arc"; case EType::Ellipse: return "Ellipse"; case EType::Polyline: return "Polyline"; case EType::Spline: return "Spline"; case EType::Solid: return "2D solid";
    case EType::Text: return "Text"; case EType::MText: return "Multiline text"; case EType::Dimension: return "Dimension"; case EType::Leader: return "Leader"; case EType::Hatch: return "Hatch";
    case EType::Insert: return "Block reference"; case EType::AttDef: return "Attribute definition"; case EType::Wipeout: return "Wipeout"; case EType::Viewport: return "Viewport"; case EType::Image: return "Picture";
  }
  return "Object";
}
}  // namespace
bool beginWindow(const char* title, bool* open, ImVec2 size, float k, bool stays) {
  ImGui::SetNextWindowSize({size.x * k, size.y * k}, ImGuiCond_Appearing);
  ImVec2 c = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(c, ImGuiCond_Appearing, {0.5f, 0.5f});
  bool shown = ImGui::Begin(title, open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
  if (open && !stays && !escapeTaken && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) *open = false;
  return shown;
}
namespace {
bool begin(const char* title, bool* open, ImVec2 size, float k) { return beginWindow(title, open, size, k); }
}  // namespace

// ---- making changes ------------------------------------------------------------------------------------------------

void DraftUi::edit(const std::string& label, const std::function<void()>& f) {
  if (ses().busy()) ses().escape();
  auto keep = ses().selection;
  d().db.begin(label);
  f();
  d().db.commit();
  ses().selection = keep;
  ses().prune();
}
void DraftUi::changeTables(const std::string& label, const std::function<void(Tables&)>& f) {
  const bool busy = ses().busy();
  Tables t = d().db.tables();
  f(t);
  if (!busy) d().db.begin(label);
  d().db.setTables(std::move(t));
  if (!busy) d().db.commit();
}

bool DraftUi::lengthField(const char* id, double& v, float w, bool plain) {
  auto show = [&](double q) { return plain ? formatLength(q, 2, 6) : ses().len(q); };
  ImGuiID key = ImGui::GetID(id);
  std::string k = std::to_string(key);
  auto it = fieldText_.find(k);
  std::string t = it != fieldText_.end() ? it->second : show(v);
  ImGui::SetNextItemWidth(w == 0 ? -FLT_MIN : w);
  bool enter = ImGui::InputText(id, &t, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  if (ImGui::IsItemActive()) fieldText_[k] = t;
  else if (it != fieldText_.end()) {
    std::string typed = it->second;
    fieldText_.erase(it);
    if (enter || ImGui::IsItemDeactivatedAfterEdit() || typed != show(v)) {
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return false;
      if (auto n = parseLength(typed); n && std::fabs(*n - v) > 1e-12) { v = *n; return true; }
    }
  }
  return false;
}

// ---- pickers ------------------------------------------------------------------------------------------------------------

bool DraftUi::colorPopup(int& index, std::optional<std::uint32_t>& rgb, bool byLayer) {
  bool done = false;
  const float c = 15 * ui_;
  auto* dl = ImGui::GetWindowDrawList();
  auto cell = [&](int i, float w) {
    ImGui::PushID(i);
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("c", {w, w})) index = i, rgb.reset(), done = true;
    dl->AddRectFilled(p, {p.x + w - 1, p.y + w - 1}, ink(i == 7 ? 0xFFFFFF : indexColor(i)));
    if (!rgb && index == i) dl->AddRect({p.x - 1, p.y - 1}, {p.x + w, p.y + w}, kAccent, 0.f, 2.f);
    if (ImGui::IsItemHovered()) { dl->AddRect(p, {p.x + w, p.y + w}, IM_COL32(255, 255, 255, 255)); ImGui::SetTooltip("Colour %d", i); }
    ImGui::PopID();
  };
  if (byLayer) {
    if (ImGui::Button("ByLayer")) index = kByLayer, rgb.reset(), done = true;
    ImGui::SameLine();
    if (ImGui::Button("ByBlock")) index = kByBlock, rgb.reset(), done = true;
  }
  for (int i = 1; i <= 9; ++i) { if (i > 1) ImGui::SameLine(0, 2); cell(i, c * 1.4f); }
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  for (int row = 0; row < 10; ++row) for (int col = 0; col < 24; ++col) { if (col) ImGui::SameLine(0, 0); cell(10 + col * 10 + (row < 5 ? 8 - row * 2 : (row - 5) * 2 + 1), c); }
  ImGui::PopStyleVar();
  for (int i = 250; i < 256; ++i) { if (i > 250) ImGui::SameLine(0, 2); cell(i, c * 1.4f); }
  ImGui::Separator();
  std::uint32_t v = rgbOf(index, rgb);
  float f[3] = {float(v >> 16 & 255) / 255.f, float(v >> 8 & 255) / 255.f, float(v & 255) / 255.f};
  ImGui::SetNextItemWidth(230 * ui_);
  if (ImGui::ColorEdit3("True colour", f)) rgb = std::uint32_t(f[0] * 255.f + 0.5f) << 16 | std::uint32_t(f[1] * 255.f + 0.5f) << 8 | std::uint32_t(f[2] * 255.f + 0.5f), index = 7;
  if (ImGui::IsItemDeactivatedAfterEdit()) done = true;
  return done;
}

bool DraftUi::colorCombo(const char* id, Props& p, float w, bool byLayer) {
  bool changed = false;
  std::uint32_t show = rgbOf(p.color, p.trueColor);
  if (!p.trueColor && p.color == kByLayer) if (auto* l = d().db.tables().layer(p.layer)) show = rgbOf(l->color, l->trueColor);
  ImGui::SetNextItemWidth(w);
  std::string name = "      " + colorName(p);
  ImVec2 at = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  if (ImGui::BeginCombo(id, name.c_str(), ImGuiComboFlags_HeightLargest)) {
    int i = p.color;
    auto c = p.trueColor;
    if (colorPopup(i, c, byLayer)) p.color = i, p.trueColor = c, changed = true, ImGui::CloseCurrentPopup();
    ImGui::EndCombo();
  }
  ImGui::GetWindowDrawList()->AddRectFilled({at.x + 5 * ui_, at.y + 4 * ui_}, {at.x + 5 * ui_ + h - 8 * ui_, at.y + h - 4 * ui_}, ink(show));
  return changed;
}

static void lineSample(ImDrawList* dl, ImVec2 p, float w, const std::vector<double>& dashes, float th = 1.3f) {
  double period = 0;
  for (double x : dashes) period += std::fabs(x);
  const double k = period > 0 ? (w / 2.5) / period : 1;
  dashed({{0, 0}, {w, 0}}, dashes, k, 1, [&](P2 a, P2 b) { dl->AddLine({p.x + float(a.x), p.y}, {p.x + float(b.x), p.y}, kInk, th); });
}

bool DraftUi::linetypeCombo(const char* id, std::string& v, float w, bool byLayer) {
  bool changed = false;
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo(id, v.c_str())) {
    std::vector<std::string> names;
    if (byLayer) names = {"ByLayer", "ByBlock"};
    for (auto& l : d().db.tables().linetypes) names.push_back(l.name);
    for (auto& n : names) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::Selectable(n.c_str(), sameName(n, v), 0, {std::max(260.f * ui_, w), 0})) v = n, changed = true;
      if (auto* l = d().db.tables().linetype(n)) lineSample(ImGui::GetWindowDrawList(), {p.x + 150 * ui_, p.y + ImGui::GetTextLineHeight() / 2}, 100 * ui_, l->dashes);
    }
    ImGui::Separator();
    if (ImGui::Selectable("Line type manager...")) linetype_ = true;
    ImGui::EndCombo();
  }
  return changed;
}

bool DraftUi::lineweightCombo(const char* id, int& v, float w, bool byLayer) {
  bool changed = false;
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo(id, weightName(v).c_str())) {
    std::vector<int> ws;
    if (byLayer) ws = {kLwByLayer, kLwByBlock};
    ws.insert(ws.end(), std::begin(kWeights), std::end(kWeights));
    for (int k : ws) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::Selectable(weightName(k).c_str(), k == v, 0, {std::max(200.f * ui_, w), 0})) v = k, changed = true;
      if (k >= 0) ImGui::GetWindowDrawList()->AddLine({p.x + 80 * ui_, p.y + ImGui::GetTextLineHeight() / 2}, {p.x + 180 * ui_, p.y + ImGui::GetTextLineHeight() / 2}, kInk, std::max(1.f, float(k) / 100 * 3.8f * ui_));
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool DraftUi::layerPicker(const char* id, std::string& v, float w) {
  bool changed = false;
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo(id, v.c_str(), ImGuiComboFlags_HeightLarge)) {
    std::vector<const LayerDef*> ls;
    for (auto& l : d().db.tables().layers) ls.push_back(&l);
    std::sort(ls.begin(), ls.end(), [](auto* a, auto* b) { return lower(a->name) < lower(b->name); });
    for (auto* l : ls) if (ImGui::Selectable(l->name.c_str(), sameName(l->name, v))) v = l->name, changed = true;
    ImGui::EndCombo();
  }
  return changed;
}

// The layer list in the ribbon: switches on the left, colour, then the name.
void DraftUi::layerCombo(float w) {
  auto& t = d().db.tables();
  std::string cur = t.current.layer;
  const bool sel = !ses().busy() && !ses().selection.empty();
  if (sel) {
    cur.clear();
    bool first = true;
    for (Id i : ses().selection) if (auto* e = d().db.get(i)) { if (first) cur = e->props.layer, first = false; else if (!sameName(cur, e->props.layer)) { cur = "(several)"; break; } }
  }
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 at = ImGui::GetCursorScreenPos();
  const float h = ImGui::GetFrameHeight(), is = 15 * ui_;
  auto row = [&](ImDrawList* k, const LayerDef& l, ImVec2 p, float rh) {
    float y = p.y + (rh - is) / 2;
    drawIcon(k, "BULB", {p.x, y}, is, l.on ? IM_COL32(255, 220, 90, 255) : kDim, kDim);
    drawIcon(k, l.frozen ? "SNOW" : "SUN", {p.x + 19 * ui_, y}, is, l.frozen ? IM_COL32(120, 200, 255, 255) : IM_COL32(255, 200, 90, 255), kDim);
    drawIcon(k, l.locked ? "LOCK" : "OPENLOCK", {p.x + 38 * ui_, y}, is, l.locked ? IM_COL32(255, 160, 80, 255) : kDim, kDim);
    k->AddRectFilled({p.x + 58 * ui_, y + 1}, {p.x + 58 * ui_ + is - 1, y + is}, ink(rgbOf(l.color, l.trueColor)));
  };
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo("##layers", "", ImGuiComboFlags_HeightLarge)) {
    std::vector<LayerDef> ls = t.layers;
    std::sort(ls.begin(), ls.end(), [](auto& a, auto& b) { return lower(a.name) < lower(b.name); });
    auto* pdl = ImGui::GetWindowDrawList();
    const float rh = ImGui::GetTextLineHeight() + 6 * ui_;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##find", "Find a layer", &layerFilter_);
    for (auto& l : ls) {
      if (!layerFilter_.empty() && lower(l.name).find(lower(layerFilter_)) == std::string::npos) continue;
      ImGui::PushID(l.name.c_str());
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
      bool hit = ImGui::Selectable("##r", sameName(l.name, cur), 0, {std::max(w, 260 * ui_), rh});
      ImGui::PopItemFlag();
      row(pdl, l, p, rh);
      pdl->AddText({p.x + 80 * ui_, p.y + 3 * ui_}, l.on && !l.frozen ? kInk : kDim, l.name.c_str());
      if (hit) {
        float x = ImGui::GetMousePos().x - p.x;
        int what = x < 19 * ui_ ? 0 : x < 38 * ui_ ? 1 : x < 57 * ui_ ? 2 : 3;
        std::string n = l.name;
        if (what < 3) changeTables("Layer", [&](Tables& k) {
          auto* q = k.layer(n);
          if (what == 0) q->on = !q->on;
          if (what == 1) { if (sameName(k.current.layer, n)) print("Cannot freeze the current layer."); else q->frozen = !q->frozen; }
          if (what == 2) q->locked = !q->locked;
        });
        else {
          if (sel) edit("Layer", [&] { for (Id i : ses().selection) if (auto* e = d().db.get(i); e && d().db.editable(i)) { Entity k = *e; k.props.layer = n; d().db.set(i, k); } });
          else if (l.frozen) print("Cannot make a frozen layer current.");
          else changeTables("Current layer", [&](Tables& k) { k.current.layer = n; });
          ImGui::CloseCurrentPopup();
        }
      }
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (auto* l = t.layer(cur)) row(dl, *l, {at.x + 6 * ui_, at.y}, h);
  dl->PushClipRect(at, {at.x + w - h, at.y + h}, true);
  dl->AddText({at.x + (t.layer(cur) ? 86 : 8) * ui_, at.y + (h - ImGui::GetFontSize()) / 2}, kInk, cur.c_str());
  dl->PopClipRect();
}

// ---- properties ------------------------------------------------------------------------------------------------------------

void DraftUi::properties(ImVec2 p, ImVec2 size) {
  ImGui::SetNextWindowPos(p);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * ui_, 6 * ui_});
  ImGui::Begin("##properties", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
  auto& db = d().db;
  auto& s = ses();
  ImGui::TextUnformatted("Properties");
  ImGui::SameLine(size.x - 26 * ui_);
  if (iconButton("x", "CLOSE", "", {16 * ui_, 16 * ui_}, false, "Close (Ctrl+1)", 0)) prefs_.properties = false;

  static int filter = -1;
  static std::set<Id> lastSel;
  std::vector<Id> ids;
  if (!s.busy()) ids.assign(s.selection.begin(), s.selection.end());
  if (!s.busy() && lastSel != s.selection) filter = -1, lastSel = s.selection;
  std::map<EType, int> counts;
  for (Id i : ids) if (auto* e = db.get(i)) counts[e->type]++;
  std::string label = ids.empty() ? "No selection" : counts.size() == 1 ? std::string(kind(counts.begin()->first)) + (ids.size() > 1 ? " (" + std::to_string(ids.size()) + ")" : "") : "All (" + std::to_string(ids.size()) + ")";
  if (filter >= 0 && counts.count(EType(filter))) label = std::string(kind(EType(filter))) + " (" + std::to_string(counts[EType(filter)]) + ")";
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::BeginCombo("##kind", label.c_str())) {
    if (counts.size() > 1 && ImGui::Selectable(("All (" + std::to_string(ids.size()) + ")").c_str(), filter < 0)) filter = -1;
    for (auto& [k, n] : counts) if (ImGui::Selectable((std::string(kind(k)) + " (" + std::to_string(n) + ")").c_str(), filter == int(k))) filter = int(k);
    ImGui::EndCombo();
  }
  if (filter >= 0) std::erase_if(ids, [&](Id i) { auto* e = db.get(i); return !e || int(e->type) != filter; });

  // One row: name on the left, the field on the right.
  auto section = [&](const char* n) { return ImGui::CollapsingHeader(n, ImGuiTreeNodeFlags_DefaultOpen); };
  auto name = [&](const char* n) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImVec4(0.72f, 0.76f, 0.80f, 1), "%s", n);
    ImGui::SameLine(98 * ui_);
    ImGui::PushID(n);
  };
  auto done = [] { ImGui::PopID(); };
  auto each = [&](const std::string& what, const std::function<void(Entity&)>& f) {
    edit(what, [&] { for (Id i : ids) if (auto* e = db.get(i); e && db.editable(i)) { Entity k = *e; f(k); if (!(k == *e)) db.set(i, k); } });
  };
  const float w = size.x - 98 * ui_ - 24 * ui_;
  if (ids.empty()) {
    Tables t = db.tables();
    Props q = t.current;
    if (section("New objects")) {
      name("Color"); if (colorCombo("##c", q, w, true)) changeTables("Color", [&](Tables& k) { k.current.color = q.color; k.current.trueColor = q.trueColor; }); done();
      name("Layer"); if (layerPicker("##l", q.layer, w)) changeTables("Layer", [&](Tables& k) { k.current.layer = q.layer; }); done();
      name("Linetype"); if (linetypeCombo("##t", q.linetype, w, true)) changeTables("Linetype", [&](Tables& k) { k.current.linetype = q.linetype; }); done();
      name("Line scale"); if (numberField("##s", q.ltscale, w)) changeTables("Linetype scale", [&](Tables& k) { k.current.ltscale = std::max(1e-6, q.ltscale); }); done();
      name("Line weight"); if (lineweightCombo("##w", q.lineweight, w, true)) changeTables("Lineweight", [&](Tables& k) { k.current.lineweight = q.lineweight; }); done();
    }
    if (section("Drawing")) {
      name("Text style");
      ImGui::SetNextItemWidth(w);
      if (ImGui::BeginCombo("##ts", t.textStyle.c_str())) { for (auto& k : t.textStyles) if (ImGui::Selectable(k.name.c_str(), k.name == t.textStyle)) changeTables("Text style", [&](Tables& q2) { q2.textStyle = k.name; }); ImGui::EndCombo(); }
      done();
      name("Text height"); { double h = t.textHeight; if (lengthField("##th", h, w) && h > 0) changeTables("Text height", [&](Tables& k) { k.textHeight = h; }); } done();
      name("Dim style");
      ImGui::SetNextItemWidth(w);
      if (ImGui::BeginCombo("##ds", t.dimStyle.c_str())) { for (auto& k : t.dimStyles) if (ImGui::Selectable(k.name.c_str(), k.name == t.dimStyle)) changeTables("Dimension style", [&](Tables& q2) { q2.dimStyle = k.name; }); ImGui::EndCombo(); }
      done();
      name("Dim scale"); { double k0 = t.dimStyleDef(t.dimStyle).scale; if (numberField("##dk", k0, w) && k0 > 0) changeTables("Dimension scale", [&](Tables& k) { for (auto& q2 : k.dimStyles) if (sameName(q2.name, k.dimStyle)) q2.scale = k0; }); } done();
      name("All lines x"); { double k0 = t.ltscale; if (numberField("##lk", k0, w) && k0 > 0) changeTables("Line type scale", [&](Tables& k) { k.ltscale = k0; }); } done();
      name("Units"); if (ImGui::Button(t.insunits.c_str(), {w, 0})) units_ = true; done();
    }
    if (section("View")) {
      P2 c = d().view().center;
      name("Center X"); if (lengthField("##cx", c.x, w)) d().view().center = c; done();
      name("Center Y"); if (lengthField("##cy", c.y, w)) d().view().center = c; done();
      double h = d().view().pixel * areaSize_.y;
      name("Height"); if (lengthField("##vh", h, w) && h > 0) d().view().pixel = h / areaSize_.y; done();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    return;
  }
  const Entity first = *db.get(ids[0]);
  auto same = [&](auto get) { auto v = get(first); for (Id i : ids) if (auto* e = db.get(i); e && !(get(*e) == v)) return false; return true; };
  auto number = [&](const char* n, const std::function<double(const Entity&)>& get, const std::function<void(Entity&, double)>& set) {
    name(n);
    double v = get(first);
    if (!same(get)) {
      std::string t;
      ImGui::SetNextItemWidth(w);
      if (ImGui::InputTextWithHint("##v", "*Varies*", &t, ImGuiInputTextFlags_EnterReturnsTrue)) if (auto k = parseLength(t)) each(n, [&](Entity& e) { set(e, *k); });
    } else if (lengthField("##v", v, w)) each(n, [&](Entity& e) { set(e, v); });
    done();
  };
  auto shown = [&](const char* n, const std::string& v) {
    name(n);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(v.c_str());
    done();
  };
  auto degrees = [&](const char* n, const std::function<double(const Entity&)>& get, const std::function<void(Entity&, double)>& set) {
    number(n, [&, get](const Entity& e) { double a = norm2pi(get(e)) * 180 / kPi; return std::round(a * 1e9) / 1e9; }, [&, set](Entity& e, double v) { set(e, v * kPi / 180); });
  };
  if (section("General")) {
    Props q = first.props;
    name("Color");
    if (!same([](const Entity& e) { return std::pair(e.props.color, e.props.trueColor); })) q.color = kByBlock;
    if (colorCombo("##c", q, w, true)) each("Color", [&](Entity& e) { e.props.color = q.color; e.props.trueColor = q.trueColor; });
    done();
    name("Layer");
    std::string l = same([](const Entity& e) { return e.props.layer; }) ? q.layer : "*Varies*";
    if (layerPicker("##l", l, w)) each("Layer", [&](Entity& e) { e.props.layer = l; });
    done();
    name("Linetype");
    std::string lt = same([](const Entity& e) { return e.props.linetype; }) ? q.linetype : "*Varies*";
    if (linetypeCombo("##t", lt, w, true)) each("Linetype", [&](Entity& e) { e.props.linetype = lt; });
    done();
    number("Line scale", [](const Entity& e) { return e.props.ltscale; }, [](Entity& e, double v) { if (v > 0) e.props.ltscale = v; });
    name("Line weight");
    int lw = q.lineweight;
    if (lineweightCombo("##w", lw, w, true)) each("Lineweight", [&](Entity& e) { e.props.lineweight = lw; });
    done();
  }
  std::set<EType> kinds;
  for (Id i : ids) if (auto* e = db.get(i)) kinds.insert(e->type);
  if (kinds.size() == 1) {
    const EType ty = first.type;
    auto coord = [&](const char* nx, const char* ny, std::size_t k) {
      number(nx, [k](const Entity& e) { return e.p(k).x; }, [k](Entity& e, double v) { e.v[k].p.x = v; });
      number(ny, [k](const Entity& e) { return e.p(k).y; }, [k](Entity& e, double v) { e.v[k].p.y = v; });
    };
    if (ty == EType::Text || ty == EType::MText || ty == EType::Dimension || ty == EType::Leader || ty == EType::AttDef) {
      if (section("Text")) {
        name("Contents");
        static Id editing = 0;
        static std::string buf;
        std::string now = ty == EType::AttDef ? (first.attribs.empty() ? "" : first.attribs[0].tag) : !first.field.empty() ? first.field : first.text;
        if (editing != ids[0]) buf = now;
        ImGui::SetNextItemWidth(w);
        if (ty == EType::MText) ImGui::InputTextMultiline("##txt", &buf, {w, 58 * ui_}); else ImGui::InputTextWithHint("##txt", ty == EType::Dimension ? "measured" : "", &buf);
        if (ImGui::IsItemActivated()) editing = ids[0];
        if (ImGui::IsItemDeactivatedAfterEdit() && buf != now) each("Text", [&](Entity& e) { if (ty == EType::AttDef) { if (e.attribs.empty()) e.attribs.resize(1); e.attribs[0].tag = buf; } else e.text = buf; });
        if (!ImGui::IsItemActive()) editing = 0;
        done();
        name("Style");
        ImGui::SetNextItemWidth(w);
        if (ImGui::BeginCombo("##st", first.style.c_str())) {
          auto pickStyle = [&](const std::string& n) { if (ImGui::Selectable(n.c_str(), sameName(n, first.style))) each("Style", [&](Entity& e) { e.style = n; }); };
          if (ty == EType::Dimension || ty == EType::Leader) for (auto k : db.tables().dimStyles) pickStyle(k.name);
          else for (auto k : db.tables().textStyles) pickStyle(k.name);
          ImGui::EndCombo();
        }
        done();
        if (ty != EType::Dimension && ty != EType::Leader) {
          number("Height", [](const Entity& e) { return e.height; }, [](Entity& e, double v) { if (v > 0) e.height = v; });
          degrees("Rotation", [](const Entity& e) { return e.rotation; }, [](Entity& e, double v) { e.rotation = v; });
          number("Width factor", [](const Entity& e) { return e.widthFactor; }, [](Entity& e, double v) { if (v > 0) e.widthFactor = v; });
          if (ty == EType::MText) number("Box width", [](const Entity& e) { return e.boxWidth; }, [](Entity& e, double v) { e.boxWidth = std::max(0.0, v); });
          name("Justify");
          static const char* js[] = {"Left", "Top left", "Top center", "Top right", "Middle left", "Middle center", "Middle right", "Bottom left", "Bottom center", "Bottom right"};
          ImGui::SetNextItemWidth(w);
          if (ImGui::BeginCombo("##j", js[std::clamp(first.attach, 0, 9)])) { for (int k = ty == EType::MText ? 1 : 0; k < 10; ++k) if (ImGui::Selectable(js[k], first.attach == k)) each("Justify", [&](Entity& e) { e.attach = k; }); ImGui::EndCombo(); }
          done();
        }
        if (ty == EType::Dimension) shown("Measured", first.dim == "Angular" ? s.ang(measured(first)) : s.len(measured(first)));
      }
    }
    if (section("Geometry")) {
      switch (ty) {
        case EType::Line:
          coord("Start X", "Start Y", 0);
          coord("End X", "End Y", 1);
          number("Length", [](const Entity& e) { return dist(e.p(0), e.p(1)); }, [](Entity& e, double v) { if (v > 0) e.v[1].p = e.p(0) + (e.p(1) - e.p(0)).unit() * v; });
          degrees("Angle", [](const Entity& e) { return (e.p(1) - e.p(0)).angle(); }, [](Entity& e, double v) { e.v[1].p = polar(e.p(0), v, dist(e.p(0), e.p(1))); });
          shown("Delta X", s.len(first.p(1).x - first.p(0).x));
          shown("Delta Y", s.len(first.p(1).y - first.p(0).y));
          break;
        case EType::Circle:
          coord("Center X", "Center Y", 0);
          number("Radius", [](const Entity& e) { return e.radius; }, [](Entity& e, double v) { if (v > 0) e.radius = v; });
          number("Diameter", [](const Entity& e) { return e.radius * 2; }, [](Entity& e, double v) { if (v > 0) e.radius = v / 2; });
          number("Circumference", [](const Entity& e) { return e.radius * 2 * kPi; }, [](Entity& e, double v) { if (v > 0) e.radius = v / 2 / kPi; });
          number("Area", [](const Entity& e) { return e.radius * e.radius * kPi; }, [](Entity& e, double v) { if (v > 0) e.radius = std::sqrt(v / kPi); });
          break;
        case EType::Arc:
          coord("Center X", "Center Y", 0);
          number("Radius", [](const Entity& e) { return e.radius; }, [](Entity& e, double v) { if (v > 0) e.radius = v; });
          degrees("Start angle", [](const Entity& e) { return e.a0; }, [](Entity& e, double v) { e.a0 = norm2pi(v); e.a1 = e.a0 + norm2pi(e.a1 - e.a0); });
          degrees("End angle", [](const Entity& e) { return e.a1; }, [](Entity& e, double v) { e.a1 = e.a0 + norm2pi(v - e.a0); });
          shown("Arc length", s.len(length(first)));
          break;
        case EType::Ellipse:
          coord("Center X", "Center Y", 0);
          number("Major radius", [](const Entity& e) { return e.major.len(); }, [](Entity& e, double v) { double m = e.major.len() * e.ratio; if (v >= m && v > 0) e.major = e.major.unit() * v, e.ratio = m / v; });
          number("Minor radius", [](const Entity& e) { return e.major.len() * e.ratio; }, [](Entity& e, double v) { if (v > 0 && v <= e.major.len()) e.ratio = v / e.major.len(); });
          shown("Area", s.len(area(first)));
          break;
        case EType::Polyline: {
          static int vtx = 0;
          vtx = std::clamp(vtx, 0, int(first.v.size()) - 1);
          name("Vertex");
          ImGui::SetNextItemWidth(w);
          int one = vtx + 1;
          if (ImGui::InputInt("##vx", &one)) vtx = std::clamp(one - 1, 0, int(first.v.size()) - 1);
          done();
          if (ids.size() == 1) {
            coord("Vertex X", "Vertex Y", std::size_t(vtx));
            number("Start width", [&](const Entity& e) { return e.v[std::size_t(vtx)].w0; }, [&](Entity& e, double v) { e.v[std::size_t(vtx)].w0 = std::max(0.0, v); });
            number("End width", [&](const Entity& e) { return e.v[std::size_t(vtx)].w1; }, [&](Entity& e, double v) { e.v[std::size_t(vtx)].w1 = std::max(0.0, v); });
          }
          number("All widths", [](const Entity& e) { return e.v[0].w0; }, [](Entity& e, double v) { for (auto& q : e.v) q.w0 = q.w1 = std::max(0.0, v); });
          name("Closed");
          bool c = first.closed;
          if (ImGui::Checkbox("##cl", &c)) each("Closed", [&](Entity& e) { e.closed = c; });
          done();
          shown("Length", s.len(length(first)));
          shown("Area", s.len(area(first)));
          break;
        }
        case EType::Hatch: {
          if (auto fade = gradient(first)) {
            // Two colours running into each other instead of a pattern.
            for (int second = 0; second < 2; ++second) {
              const std::uint32_t c = second ? fade->to : fade->from;
              float f[3] = {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255};
              name(second ? "To colour" : "From colour");
              if (ImGui::ColorEdit3(second ? "##gt" : "##gf", f, ImGuiColorEditFlags_NoInputs))
                each("Gradient", [&](Entity& e) {
                  auto g = gradient(e);
                  if (!g) return;
                  (second ? g->to : g->from) = std::uint32_t(f[0] * 255 + 0.5f) << 16 | std::uint32_t(f[1] * 255 + 0.5f) << 8 | std::uint32_t(f[2] * 255 + 0.5f);
                  e.block = g->text();
                });
              done();
            }
          } else {
          name("Pattern");
          ImGui::SetNextItemWidth(w);
          if (ImGui::BeginCombo("##hp", first.pattern.c_str())) { for (auto& k : hatchPatterns()) if (ImGui::Selectable(k.name.c_str(), k.name == first.pattern)) each("Pattern", [&](Entity& e) { setPattern(e, k.name, e.patternScale, e.patternAngle, db.tables().metric); }); ImGui::EndCombo(); }
          done();
          number("Scale", [](const Entity& e) { return e.patternScale; }, [](Entity& e, double v) {
            if (v <= 0) return;
            double k = v / e.patternScale;
            for (auto& l : e.patternLines) { l.step = l.step * k; for (auto& q : l.dashes) q *= k; }
            e.patternScale = v;
          });
          }
          degrees("Angle", [](const Entity& e) { return e.patternAngle; }, [](Entity& e, double v) { for (auto& l : e.patternLines) l.angle += (v - e.patternAngle) * 180 / kPi; e.patternAngle = v; });
          name("Follows edge");
          { bool c = !first.sources.empty(); if (ImGui::Checkbox("##as", &c)) each("Follow the edge", [&](Entity& e) { e.sources = c ? boundarySources(db, e.loops) : std::vector<Id>{}; }); }
          ImGui::SetItemTooltip("Filled again when the objects around it change");
          done();
          double a = 0;
          for (Id i : ids) a += area(*db.get(i));
          shown(ids.size() > 1 ? "Total area" : "Area", s.len(a));
          break;
        }
        case EType::Insert: {
          shown("Name", first.block);
          coord("Position X", "Position Y", 0);
          number("Scale X", [](const Entity& e) { return e.sx; }, [](Entity& e, double v) { if (v != 0) e.sx = v; });
          number("Scale Y", [](const Entity& e) { return e.sy; }, [](Entity& e, double v) { if (v != 0) e.sy = v; });
          degrees("Rotation", [](const Entity& e) { return e.rotation; }, [](Entity& e, double v) { e.rotation = v; });
          if (ids.size() == 1 && !first.attribs.empty()) {
            ImGui::SeparatorText("Attributes");
            for (std::size_t k = 0; k < first.attribs.size(); ++k) {
              name(first.attribs[k].tag.c_str());
              std::string key = "att" + std::to_string(ids[0]) + "." + std::to_string(k);
              std::string t = fieldText_.count(key) ? fieldText_[key] : first.attribs[k].value;
              ImGui::SetNextItemWidth(w);
              ImGui::InputText("##a", &t);
              if (ImGui::IsItemActive()) fieldText_[key] = t;
              else if (fieldText_.count(key)) { std::string v = fieldText_[key]; fieldText_.erase(key); if (v != first.attribs[k].value) each("Attribute", [&](Entity& e) { e.attribs[k].value = v; }); }
              done();
            }
          }
          break;
        }
        case EType::Viewport: {
          number("Width", [](const Entity& e) { return e.sx; }, [](Entity& e, double v) { if (v > 0) e.sx = v; });
          number("Height", [](const Entity& e) { return e.sy; }, [](Entity& e, double v) { if (v > 0) e.sy = v; });
          name("Scale");
          std::string now = first.patternScale >= 1 ? formatLength(first.patternScale, 2, 3) + ":1" : "1:" + formatLength(1 / first.patternScale, 2, 3);
          ImGui::SetNextItemWidth(w);
          if (ImGui::BeginCombo("##vs", now.c_str())) {
            for (double k : {1., 2., 5., 10., 20., 25., 50., 75., 100., 150., 200., 250., 500., 1000.}) if (ImGui::Selectable(("1:" + formatLength(k, 2, 0)).c_str())) each("Viewport scale", [&](Entity& e) { e.patternScale = 1 / k; });
            ImGui::EndCombo();
          }
          done();
          number("Custom 1:", [](const Entity& e) { return 1 / e.patternScale; }, [](Entity& e, double v) { if (v > 0) e.patternScale = 1 / v; });
          coord("Shows X", "Shows Y", 1);
          degrees("Turned", [](const Entity& e) { return e.rotation; }, [](Entity& e, double v) { e.rotation = std::remainder(v, 2 * kPi); });
          name("View locked");
          { bool c = first.closed; if (ImGui::Checkbox("##lk", &c)) each("Lock view", [&](Entity& e) { e.closed = c; }); }
          done();
          break;
        }
        case EType::Image: {
          coord("Position X", "Position Y", 0);
          auto fit = [](Entity& e, double w, double h) { P2 u = (e.p(1) - e.p(0)).unit(), n = (e.p(2) - e.p(0)).unit(); if (w > 0 && h > 0) e.v[1].p = e.p(0) + u * w, e.v[2].p = e.p(0) + n * h; };
          number("Width", [](const Entity& e) { return dist(e.p(0), e.p(1)); }, [fit](Entity& e, double v) { fit(e, v, v * dist(e.p(0), e.p(2)) / dist(e.p(0), e.p(1))); });
          number("Height", [](const Entity& e) { return dist(e.p(0), e.p(2)); }, [fit](Entity& e, double v) { fit(e, v * dist(e.p(0), e.p(1)) / dist(e.p(0), e.p(2)), v); });
          degrees("Rotation", [](const Entity& e) { return (e.p(1) - e.p(0)).angle(); }, [](Entity& e, double v) { transform(e, Xform::rotate(e.p(0), v - (e.p(1) - e.p(0)).angle())); });
          shown("File", first.text);
          shown("Clipped", first.loops.empty() ? "No" : "Yes");
          break;
        }
        default:
          if (!first.v.empty()) coord("Position X", "Position Y", 0);
          if (first.isCurve()) shown("Length", ty == EType::XLine || ty == EType::Ray ? "endless" : s.len(length(first)));
      }
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

// ---- layers ------------------------------------------------------------------------------------------------------------------

void DraftUi::layerWindow() {
  if (!layers_) return;
  if (begin("Layer Properties", &layers_, {860, 440}, ui_)) {
    auto& db = d().db;
    auto newName = [&] { for (int i = 1;; ++i) { std::string n = "Layer" + std::to_string(i); if (!db.tables().layer(n)) return n; } };
    if (iconButton("new", "NEW", "New layer", {104 * ui_, 26 * ui_}, false, "", 2)) {
      std::string n = newName();
      changeTables("New layer", [&](Tables& t) { LayerDef l; if (layerSel_.size() == 1) if (auto* q = t.layer(*layerSel_.begin())) l = *q; l.name = n; t.layers.push_back(l); });
      layerSel_ = {n};
      renaming_ = renameText_ = n;
    }
    ImGui::SameLine();
    if (iconButton("del", "ERASE", "Delete", {80 * ui_, 26 * ui_}, false, "", 2)) {
      std::set<std::string> used;
      auto note = [&](const Entity& e) { used.insert(lower(e.props.layer)); };
      for (Id i : db.orderOf("")) note(*db.get(i));
      for (auto& l : db.tables().layouts) for (Id i : db.orderOf(l.name)) note(*db.get(i));
      for (auto& [n, b] : db.tables().blocks) for (auto& e : b->entities) note(e);
      int kept = 0;
      changeTables("Delete layer", [&](Tables& t) {
        for (auto& n : layerSel_) {
          if (n == "0" || sameName(n, t.current.layer) || used.count(lower(n))) { ++kept; continue; }
          std::erase_if(t.layers, [&](auto& l) { return sameName(l.name, n); });
        }
      });
      if (kept) print("Layer 0, the current layer and layers with objects stay. Use LAYDEL to delete a layer with its objects.");
      layerSel_.clear();
    }
    ImGui::SameLine();
    if (iconButton("cur", "LAYMCUR", "Set current", {110 * ui_, 26 * ui_}, false, "", 2) && layerSel_.size() == 1) {
      std::string n = *layerSel_.begin();
      if (auto* l = db.tables().layer(n); l && l->frozen) print("Cannot make a frozen layer current.");
      else changeTables("Current layer", [&](Tables& t) { t.current.layer = n; });
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("   Current layer: %s   ", db.tables().current.layer.c_str());
    ImGui::SameLine();
    if (ImGui::Button("States")) ImGui::OpenPopup("states");
    if (ImGui::BeginPopup("states")) {
      static std::string fresh;
      auto act = [&](const char* key, const std::string& n) {
        if (ses().busy()) ses().escape();
        ses().start("LAYERSTATE");
        ses().text(key);
        if (ses().busy()) ses().text(n);
        requests();
      };
      ImGui::SetNextItemWidth(160 * ui_);
      ImGui::InputTextWithHint("##s", "Name", &fresh);
      ImGui::SameLine();
      ImGui::BeginDisabled(fresh.empty());
      if (ImGui::Button("Save as they are now")) act("Save", fresh), fresh.clear();
      ImGui::EndDisabled();
      const auto have = db.tables().layerStates;
      if (have.empty()) ImGui::TextDisabled("Saves which layers are on, frozen and locked, and their colours.");
      for (auto& [n, l] : have) {
        ImGui::PushID(n.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(n.c_str());
        ImGui::SameLine(170 * ui_);
        if (ImGui::Button("Restore")) act("Restore", n);
        ImGui::SameLine();
        if (ImGui::Button("Delete")) act("Delete", n);
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - 210 * ui_);
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::InputTextWithHint("##find", "Find a layer", &layerFilter_);
    if (ImGui::BeginTable("t", 11, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable, {0, -26 * ui_})) {
      ImGui::TableSetupScrollFreeze(0, 1);
      const auto fx = ImGuiTableColumnFlags_WidthFixed, no = ImGuiTableColumnFlags_NoSort;
      ImGui::TableSetupColumn("", fx | no, 20 * ui_);
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 2);
      ImGui::TableSetupColumn("On", fx | no, 28 * ui_);
      ImGui::TableSetupColumn("Freeze", fx | no, 48 * ui_);
      ImGui::TableSetupColumn("Lock", fx | no, 36 * ui_);
      ImGui::TableSetupColumn("Color", fx, 96 * ui_);
      ImGui::TableSetupColumn("Linetype", fx | no, 116 * ui_);
      ImGui::TableSetupColumn("Lineweight", fx | no, 84 * ui_);
      ImGui::TableSetupColumn("Fade", fx | no, 46 * ui_);
      ImGui::TableSetupColumn("Plot", fx | no, 34 * ui_);
      ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch | no, 1);
      ImGui::TableHeadersRow();
      std::vector<LayerDef> ls = db.tables().layers;
      int by = 1;
      bool down = false;
      if (auto* sp = ImGui::TableGetSortSpecs(); sp && sp->SpecsCount) by = sp->Specs[0].ColumnIndex, down = sp->Specs[0].SortDirection == ImGuiSortDirection_Descending;
      std::stable_sort(ls.begin(), ls.end(), [&](auto& a, auto& b) { bool r = by == 5 && a.color != b.color ? a.color < b.color : lower(a.name) < lower(b.name); return down ? !r && lower(a.name) != lower(b.name) : r; });
      std::function<void(Tables&)> todo;
      const std::string cur = db.tables().current.layer;
      // A switch on a selected row changes every selected row.
      auto apply = [&](const std::string& n, std::function<void(LayerDef&)> f) {
        std::set<std::string> on = layerSel_.count(n) ? layerSel_ : std::set<std::string>{n};
        todo = [on, f](Tables& t) { for (auto& k : on) if (auto* l = t.layer(k)) f(*l); };
      };
      std::string last;
      for (auto& l : ls) {
        if (!layerFilter_.empty() && lower(l.name).find(lower(layerFilter_)) == std::string::npos) continue;
        ImGui::PushID(l.name.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (sameName(l.name, cur)) { auto* dl = ImGui::GetWindowDrawList(); dl->AddLine({p.x + 2, p.y + 9 * ui_}, {p.x + 6 * ui_, p.y + 13 * ui_}, IM_COL32(110, 220, 100, 255), 2 * ui_); dl->AddLine({p.x + 6 * ui_, p.y + 13 * ui_}, {p.x + 14 * ui_, p.y + 4 * ui_}, IM_COL32(110, 220, 100, 255), 2 * ui_); }
        ImGui::TableNextColumn();
        if (renaming_ == l.name) {
          ImGui::SetNextItemWidth(-FLT_MIN);
          ImGui::SetKeyboardFocusHere();
          bool enter = ImGui::InputText("##rn", &renameText_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
          static std::string started;
          if (enter || (started == renaming_ && ImGui::IsItemDeactivated())) {
            std::string from = renaming_, to = renameText_;
            renaming_.clear();
            started.clear();
            if (!to.empty() && to != from && from != "0" && (sameName(from, to) || !db.tables().layer(to))) {
              auto fix = [&](Entity& e) { if (sameName(e.props.layer, from)) e.props.layer = to; };
              edit("Rename layer", [&] {
                Tables t = db.tables();
                t.layer(from)->name = to;
                if (sameName(t.current.layer, from)) t.current.layer = to;
                for (auto& [n, b] : t.blocks) { BlockDef c = *b; for (auto& e : c.entities) fix(e); b = std::make_shared<const BlockDef>(c); }
                std::vector<std::string> spaces{""};
                for (auto& q : t.layouts) spaces.push_back(q.name);
                db.setTables(t);
                for (auto& sp : spaces) for (Id i : std::vector<Id>(db.orderOf(sp))) if (sameName(db.get(i)->props.layer, from)) { Entity e = *db.get(i); fix(e); db.set(i, e); }
              });
              layerSel_ = {to};
            } else if (to != from) print("That layer name is taken or not allowed.");
          } else if (ImGui::IsItemActive()) started = renaming_;
        } else {
          if (ImGui::Selectable(l.name.c_str(), layerSel_.count(l.name) > 0, ImGuiSelectableFlags_AllowDoubleClick)) {
            if (ImGui::IsMouseDoubleClicked(0)) { std::string n = l.name; if (!l.frozen) todo = [n](Tables& t) { t.current.layer = n; }; }
            else if (ImGui::GetIO().KeyCtrl) { if (!layerSel_.erase(l.name)) layerSel_.insert(l.name); }
            else if (ImGui::GetIO().KeyShift && !layerSel_.empty()) {
              bool in = false;
              std::string a = *layerSel_.begin();
              for (auto& q : ls) { bool edge = q.name == a || q.name == l.name; if (edge || in) layerSel_.insert(q.name); if (edge && a != l.name) in = !in; }
            } else layerSel_ = {l.name};
          }
          if (ImGui::BeginPopupContextItem("ctx")) {
            if (!layerSel_.count(l.name)) layerSel_ = {l.name};
            if (ImGui::MenuItem("Set current")) { std::string n = l.name; todo = [n](Tables& t) { t.current.layer = n; }; }
            if (ImGui::MenuItem("Rename", "F2", false, l.name != "0")) renaming_ = renameText_ = l.name;
            if (ImGui::MenuItem("Select all")) for (auto& q : ls) layerSel_.insert(q.name);
            if (ImGui::MenuItem("Select objects on layer")) { ses().selection.clear(); for (Id i : db.order()) if (layerSel_.count(db.get(i)->props.layer) && db.editable(i)) ses().selection.insert(i); }
            ImGui::EndPopup();
          }
        }
        ImGui::TableNextColumn();
        if (iconButton("on", "BULB", "", {22 * ui_, 18 * ui_}, false, l.on ? "On" : "Off", 0)) { bool v = !l.on; apply(l.name, [v](LayerDef& q) { q.on = v; }); }
        ImVec2 q0 = ImGui::GetItemRectMin();
        drawIcon(ImGui::GetWindowDrawList(), "BULB", {q0.x + 4 * ui_, q0.y + 2 * ui_}, 14 * ui_, l.on ? IM_COL32(255, 220, 90, 255) : IM_COL32(90, 98, 108, 255), kDim);
        ImGui::TableNextColumn();
        if (iconButton("fr", l.frozen ? "SNOW" : "SUN", "", {22 * ui_, 18 * ui_}, false, l.frozen ? "Frozen" : "Thawed", 0)) {
          bool v = !l.frozen;
          std::string c = cur;
          if (v && sameName(l.name, cur)) print("Cannot freeze the current layer.");
          else apply(l.name, [v, c](LayerDef& q) { if (!v || !sameName(q.name, c)) q.frozen = v; });
        }
        ImGui::TableNextColumn();
        if (iconButton("lk", l.locked ? "LOCK" : "OPENLOCK", "", {22 * ui_, 18 * ui_}, l.locked, l.locked ? "Locked" : "Unlocked", 0)) { bool v = !l.locked; apply(l.name, [v](LayerDef& q) { q.locked = v; }); }
        ImGui::TableNextColumn();
        {
          ImVec2 c = ImGui::GetCursorScreenPos();
          Props k;
          k.color = l.color;
          k.trueColor = l.trueColor;
          std::string n = "     " + colorName(k);
          if (ImGui::Selectable((n + "##col").c_str())) ImGui::OpenPopup("colour");
          ImGui::GetWindowDrawList()->AddRectFilled({c.x + 1, c.y + 2}, {c.x + 14 * ui_, c.y + 15 * ui_}, ink(rgbOf(l.color, l.trueColor)));
          if (ImGui::BeginPopup("colour")) {
            int i = l.color;
            auto r = l.trueColor;
            if (colorPopup(i, r, false)) { apply(l.name, [i, r](LayerDef& q) { q.color = i; q.trueColor = r; }); ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
          }
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {3 * ui_, 0});
        ImGui::TableNextColumn();
        { std::string v = l.linetype; if (linetypeCombo("##lt", v, -FLT_MIN, false)) apply(l.name, [v](LayerDef& q) { q.linetype = v; }); }
        ImGui::TableNextColumn();
        { int v = l.lineweight; if (lineweightCombo("##lw", v, -FLT_MIN, false)) apply(l.name, [v](LayerDef& q) { q.lineweight = v; }); }
        ImGui::TableNextColumn();
        { int v = l.transparency; ImGui::SetNextItemWidth(-FLT_MIN); static int dragged = -1; if (ImGui::DragInt("##tr", &v, 0.5f, 0, 90, "%d%%")) dragged = v; if (ImGui::IsItemDeactivatedAfterEdit()) { int k = dragged; apply(l.name, [k](LayerDef& q) { q.transparency = std::clamp(k, 0, 90); }); } }
        ImGui::PopStyleVar();
        ImGui::TableNextColumn();
        if (iconButton("pl", l.plot ? "PRINTER" : "NOPRINTER", "", {22 * ui_, 18 * ui_}, false, l.plot ? "Plots" : "Does not plot", 0)) { bool v = !l.plot; apply(l.name, [v](LayerDef& q) { q.plot = v; }); }
        ImGui::TableNextColumn();
        {
          std::string key = "desc" + l.name, t = fieldText_.count(key) ? fieldText_[key] : l.description;
          ImGui::SetNextItemWidth(-FLT_MIN);
          ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
          ImGui::InputText("##ds", &t);
          ImGui::PopStyleColor();
          if (ImGui::IsItemActive()) fieldText_[key] = t;
          else if (fieldText_.count(key)) { std::string v = fieldText_[key]; fieldText_.erase(key); if (v != l.description) apply(l.name, [v](LayerDef& q) { q.description = v; }); }
        }
        ImGui::PopID();
      }
      if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_F2, false) && layerSel_.size() == 1 && !layerSel_.count("0")) renaming_ = renameText_ = *layerSel_.begin(), textscr_ = false;
      ImGui::EndTable();
      if (todo) changeTables("Layer", todo);
    }
    const std::size_t many = db.tables().layers.size();
    ImGui::TextDisabled("%zu layer%s. Double-click a name to make it current; F2 renames.", many, many == 1 ? "" : "s");
  }
  ImGui::End();
}

// ---- settings ------------------------------------------------------------------------------------------------------------------

void DraftUi::draftingSettings() {
  if (!dsettings_) return;
  if (begin("Drafting Settings", &dsettings_, {470, 400}, ui_)) {
    if (ImGui::BeginTabBar("t")) {
      if (ImGui::BeginTabItem("Snap and Grid")) {
        ImGui::Checkbox("Snap on (F9)", &prefs_.snap);
        lengthField("Snap spacing", prefs_.snapStep, 120 * ui_);
        ImGui::Spacing();
        ImGui::Checkbox("Grid on (F7)", &prefs_.grid);
        lengthField("Grid spacing", prefs_.gridStep, 120 * ui_);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Polar Tracking")) {
        if (ImGui::Checkbox("Polar tracking on (F10)", &prefs_.polar) && prefs_.polar) prefs_.ortho = false;
        ImGui::Text("Increment angle");
        for (double a : {90., 45., 30., 22.5, 18., 15., 10., 5.}) if (ImGui::RadioButton((formatLength(a, 2, 1) + "\xC2\xB0").c_str(), prefs_.polarStep == a)) prefs_.polarStep = a;
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Object Snap")) {
        ImGui::Checkbox("Object snap on (F3)", &prefs_.osnap);
        ImGui::SameLine(220 * ui_);
        ImGui::Checkbox("Object snap tracking on (F11)", &prefs_.otrack);
        ImGui::Separator();
        ImGui::Columns(2, nullptr, false);
        const unsigned all[] = {SnapEnd, SnapMid, SnapCenter, SnapGeoCenter, SnapNode, SnapQuadrant, SnapIntersection, SnapExtension, SnapInsertion, SnapPerpendicular, SnapTangent, SnapNearest, SnapAppInt, SnapParallel};
        for (int i = 0; i < 14; ++i) {
          bool on = prefs_.snapMask & all[i];
          if (ImGui::Checkbox(snapName(Snap(all[i])), &on)) prefs_.snapMask ^= all[i];
          if (i == 6) ImGui::NextColumn();
        }
        ImGui::Columns(1);
        if (ImGui::Button("Select all")) for (unsigned k : all) prefs_.snapMask |= k;
        ImGui::SameLine();
        if (ImGui::Button("Clear all")) prefs_.snapMask = 0;
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Dynamic Input")) {
        ImGui::Checkbox("Dynamic input on (F12)", &prefs_.dyn);
        ImGui::TextWrapped("Shows the question, the length and the angle next to the cursor. After the first point, coordinates you type are measured from the last point; put # in front for fixed coordinates. Tab goes from the length to the angle.");
        ImGui::Checkbox("Quick properties next to a selection", &prefs_.qp);
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
}

void DraftUi::optionsWindow() {
  if (!options_) return;
  if (begin("Settings", &options_, {440, 380}, ui_)) {
    ImGui::SeparatorText("Screen");
    float c[3] = {float(prefs_.background >> 16 & 255) / 255.f, float(prefs_.background >> 8 & 255) / 255.f, float(prefs_.background & 255) / 255.f};
    ImGui::SetNextItemWidth(200 * ui_);
    if (ImGui::ColorEdit3("Background", c, ImGuiColorEditFlags_NoInputs)) prefs_.background = int(c[0] * 255 + .5f) << 16 | int(c[1] * 255 + .5f) << 8 | int(c[2] * 255 + .5f);
    ImGui::SameLine();
    if (ImGui::Button("Dark")) prefs_.background = 0x212830;
    ImGui::SameLine();
    if (ImGui::Button("Black")) prefs_.background = 0x000000;
    ImGui::SameLine();
    if (ImGui::Button("White")) prefs_.background = 0xFFFFFF;
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::SliderFloat("Crosshair size", &prefs_.crosshair, 2, 100, "%.0f%%");
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::SliderFloat("Pick box", &prefs_.pickbox, 2, 20, "%.0f");
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::SliderFloat("Snap reach", &prefs_.aperture, 4, 30, "%.0f");
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::SliderFloat("Grip size", &prefs_.gripSize, 3, 12, "%.0f");
    ImGui::SeparatorText("Mouse");
    ImGui::Checkbox("Picking adds to what is picked; off: starts again, and Shift adds, as in Rhino", &prefs_.pickAdd);
    ImGui::Checkbox("Dragging moves only what is picked already", &prefs_.dragSelectedOnly);
    ImGui::Checkbox("Right-click is Enter during a command", &prefs_.rightClickEnter);
    ImGui::Checkbox("Wheel zooms the other way", &prefs_.wheelReverse);
    ImGui::SeparatorText("Safety copies");
    ImGui::SetNextItemWidth(120 * ui_);
    ImGui::InputInt("minutes between copies (0 = never)", &prefs_.autosaveMinutes);
    prefs_.autosaveMinutes = std::clamp(prefs_.autosaveMinutes, 0, 120);
    ImGui::Spacing();
    if (ImGui::Button("Drafting settings...")) dsettings_ = true;
    ImGui::SameLine();
    if (ImGui::Button("Units...")) units_ = true;
  }
  ImGui::End();
}

void DraftUi::unitsWindow() {
  if (!units_) return;
  if (begin("Drawing Units", &units_, {380, 270}, ui_)) {
    Tables t = d().db.tables();
    static const char* lu[] = {"Scientific", "Decimal", "Engineering (feet, decimal inches)", "Architectural (feet, inch fractions)", "Fractional"};
    static const char* au[] = {"Decimal degrees", "Degrees minutes seconds", "Gradians", "Radians", "Surveyor's units"};
    static const char* iu[] = {"Unitless", "Inches", "Feet", "Millimeters", "Centimeters", "Meters"};
    bool c = false;
    const float w = 230 * ui_;
    int a = std::clamp(t.lunits, 1, 5) - 1;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Length", &a, lu, 5)) t.lunits = a + 1, c = true;
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderInt("Precision", &t.luprec, 0, 8, t.lunits >= 4 ? "1/%d power of 2" : "%d decimals")) c = true;
    a = std::clamp(t.aunits, 0, 4);
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Angle", &a, au, 5)) t.aunits = a, c = true;
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderInt("Angle precision", &t.auprec, 0, 8)) c = true;
    a = 0;
    for (int i = 0; i < 6; ++i) if (sameName(t.insunits, iu[i])) a = i;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("One unit is", &a, iu, 6)) t.insunits = iu[a], c = true;
    if (c) changeTables("Units", [&](Tables& k) { k.lunits = t.lunits; k.luprec = t.luprec; k.aunits = t.aunits; k.auprec = t.auprec; k.insunits = t.insunits; });
    ImGui::Separator();
    ImGui::Text("Sample:  %s   <  %s", formatLength(66.5, t.lunits, t.luprec).c_str(), formatAngle(kPi / 4, t.aunits, t.auprec).c_str());
    ImGui::TextDisabled("Changing units never rescales what is drawn.");
  }
  ImGui::End();
}

// ---- styles ----------------------------------------------------------------------------------------------------------------------

void DraftUi::textStyleWindow() {
  if (!style_) return;
  if (begin("Text Styles", &style_, {560, 330}, ui_)) {
    Tables t = d().db.tables();
    styleSel_ = std::clamp(styleSel_, 0, int(t.textStyles.size()) - 1);
    ImGui::BeginChild("l", {170 * ui_, -34 * ui_}, ImGuiChildFlags_Borders);
    for (int i = 0; i < int(t.textStyles.size()); ++i) {
      std::string n = t.textStyles[std::size_t(i)].name + (sameName(t.textStyles[std::size_t(i)].name, t.textStyle) ? "  (current)" : "") + "##" + std::to_string(i);
      if (ImGui::Selectable(n.c_str(), styleSel_ == i)) styleSel_ = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("r", {0, -34 * ui_});
    TextStyleDef k = t.textStyles[std::size_t(styleSel_)];
    bool c = false;
    static const std::vector<std::string> fonts = fontNames();
    ImGui::SetNextItemWidth(220 * ui_);
    if (ImGui::BeginCombo("Font", k.font.c_str(), ImGuiComboFlags_HeightLarge)) {
      static std::string find;
      ImGui::InputTextWithHint("##ff", "Find", &find);
      for (auto& f : fonts) if (find.empty() || lower(f).find(lower(find)) != std::string::npos) if (ImGui::Selectable(f.c_str(), sameName(f, k.font))) k.font = f, c = true;
      ImGui::EndCombo();
    }
    c |= numberField("Height (0 = ask)", k.height, 100 * ui_);
    c |= numberField("Width factor", k.widthFactor, 100 * ui_);
    double ob = std::round(k.oblique * 180 / kPi * 1e6) / 1e6;
    if (numberField("Slant, degrees", ob, 100 * ui_)) k.oblique = std::clamp(ob, -85.0, 85.0) * kPi / 180, c = true;
    if (c) changeTables("Text style", [&](Tables& q) { k.widthFactor = std::max(0.01, k.widthFactor); k.height = std::max(0.0, k.height); q.textStyles[std::size_t(styleSel_)] = k; });
    // Sample
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += 10 * ui_;
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, {p.x + 320 * ui_, p.y + 90 * ui_}, IM_COL32(33, 40, 48, 255));
    Tables one;
    one.textStyles = {k};
    one.textStyles[0].name = "s";
    Entity e = makeText({0, 0}, "Aa Bb 123 \xC3\x98 \xC2\xB0", 30 * ui_);
    e.style = "s";
    e.widthFactor = k.widthFactor;
    std::vector<Piece> q;
    DisplayOptions o;
    display(e, one, o, q);
    dl->PushClipRect(p, {p.x + 320 * ui_, p.y + 90 * ui_}, true);
    ImVec2 b{p.x + 14 * ui_, p.y + 58 * ui_};
    for (auto& w : q) {
      if (w.width > 0) dl->AddLine({b.x + w.x0, b.y - w.y0}, {b.x + w.x1, b.y - w.y1}, kInk, 1.3f);
      else dl->AddQuadFilled({b.x + w.x0, b.y - w.y0}, {b.x + w.x1, b.y - w.y1}, {b.x + w.x2, b.y - w.y2}, {b.x + w.x3, b.y - w.y3}, kInk);
    }
    dl->PopClipRect();
    ImGui::EndChild();
    if (ImGui::Button("Set current")) changeTables("Text style", [&](Tables& q) { q.textStyle = q.textStyles[std::size_t(styleSel_)].name; });
    ImGui::SameLine();
    static std::string name;
    ImGui::SetNextItemWidth(150 * ui_);
    ImGui::InputTextWithHint("##n", "Name for a new style", &name);
    ImGui::SameLine();
    if (ImGui::Button("New") && !name.empty() && !t.textStyleDef(name)) {
      changeTables("Text style", [&](Tables& q) { auto s2 = q.textStyles[std::size_t(styleSel_)]; s2.name = name; q.textStyles.push_back(s2); q.textStyle = name; });
      styleSel_ = int(d().db.tables().textStyles.size()) - 1;
      name.clear();
    }
  }
  ImGui::End();
}

void DraftUi::dimStyleWindow() {
  if (!dimstyle_) return;
  if (begin("Dimension Styles", &dimstyle_, {760, 440}, ui_)) {
    Tables t = d().db.tables();
    dimSel_ = std::clamp(dimSel_, 0, int(t.dimStyles.size()) - 1);
    ImGui::BeginChild("l", {150 * ui_, -34 * ui_}, ImGuiChildFlags_Borders);
    for (int i = 0; i < int(t.dimStyles.size()); ++i) {
      std::string n = t.dimStyles[std::size_t(i)].name + (sameName(t.dimStyles[std::size_t(i)].name, t.dimStyle) ? "  (current)" : "") + "##" + std::to_string(i);
      if (ImGui::Selectable(n.c_str(), dimSel_ == i)) dimSel_ = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("m", {300 * ui_, -34 * ui_});
    DimStyleDef k = t.dimStyles[std::size_t(dimSel_)];
    bool c = false;
    const float w = 110 * ui_;
    c |= numberField("Overall scale", k.scale, w);
    ImGui::SeparatorText("Lines and arrows");
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Arrow", k.arrowType.c_str())) { for (auto* a : {"Closed", "Open", "Tick", "Dot", "None"}) if (ImGui::Selectable(a, k.arrowType == a)) k.arrowType = a, c = true; ImGui::EndCombo(); }
    c |= numberField("Arrow size", k.arrow, w);
    c |= numberField("Gap from the object", k.extOffset, w);
    c |= numberField("Past the dimension line", k.extBeyond, w);
    c |= numberField("Baseline spacing", k.baseline, w);
    ImGui::SeparatorText("Text");
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Text style", k.textStyle.c_str())) { for (auto& a : t.textStyles) if (ImGui::Selectable(a.name.c_str(), a.name == k.textStyle)) k.textStyle = a.name, c = true; ImGui::EndCombo(); }
    c |= numberField("Text height", k.text, w);
    c |= numberField("Gap around text", k.gap, w);
    c |= ImGui::Checkbox("Above the line", &k.textAbove);
    c |= ImGui::Checkbox("In line with the dimension", &k.textAligned);
    ImGui::SeparatorText("Units");
    static const char* lu[] = {"Scientific", "Decimal", "Engineering", "Architectural", "Fractional"};
    int a = std::clamp(k.units, 1, 5) - 1;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Format", &a, lu, 5)) k.units = a + 1, c = true;
    ImGui::SetNextItemWidth(w);
    c |= ImGui::SliderInt("Precision", &k.precision, 0, 8);
    c |= numberField("Measure x", k.lfac, w);
    c |= ImGui::Checkbox("Show trailing zeros", &k.zeroTrail);
    ImGui::SetNextItemWidth(w);
    c |= ImGui::InputText("Prefix", &k.prefix);
    ImGui::SetNextItemWidth(w);
    c |= ImGui::InputText("Suffix", &k.suffix);
    if (c) changeTables("Dimension style", [&](Tables& q) { k.scale = std::max(1e-6, k.scale); k.text = std::max(1e-6, k.text); k.arrow = std::max(0.0, k.arrow); q.dimStyles[std::size_t(dimSel_)] = k; });
    ImGui::EndChild();
    ImGui::SameLine();
    // Preview at a size that fits whatever the style's own sizes are.
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float pw = ImGui::GetContentRegionAvail().x, ph = 250 * ui_;
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, {p.x + pw, p.y + ph}, IM_COL32(33, 40, 48, 255));
    Tables one = t;
    one.dimStyles = {k};
    one.dimStyles[0].name = "s";
    const double u = k.text * k.scale;
    std::vector<Entity> es{makePolyline({{0, 0}, {u * 16, 0}, {u * 16, u * 6}, {u * 9, u * 11}, {0, u * 11}}, true), makeCircle({u * 5, u * 5}, u * 2.4)};
    auto dim = [&](const char* kd, std::vector<P2> v, double rot = 0) { Entity e; e.type = EType::Dimension; e.dim = kd; e.style = "s"; e.rotation = rot; for (P2 q : v) e.v.push_back({q}); es.push_back(e); };
    dim("Linear", {{0, 0}, {u * 16, 0}, {u * 8, -u * 4}});
    dim("Linear", {{0, 0}, {0, u * 11}, {-u * 3.5, u * 5}}, kPi / 2);
    dim("Aligned", {{u * 16, u * 6}, {u * 9, u * 11}, {u * 14.5, u * 11}});
    dim("Radius", {{u * 5, u * 5}, {u * 5 + u * 1.7, u * 5 + u * 1.7}, {u * 9, u * 8}});
    Box2 b;
    for (auto& e : es) b.add(boundsIn(e, one));
    const double px = std::max((b.hi.x - b.lo.x) / (pw - 24 * ui_), (b.hi.y - b.lo.y) / (ph - 24 * ui_));
    DisplayOptions o;
    o.pixel = px;
    std::vector<Piece> q;
    for (std::size_t i = 0; i < es.size(); ++i) { es[i].props.color = i < 2 ? 4 : 7; display(es[i], one, o, q); }
    auto at = [&](float x, float y) { return ImVec2(p.x + pw / 2 + float((double(x) - b.center().x) / px), p.y + ph / 2 - float((double(y) - b.center().y) / px)); };
    dl->PushClipRect(p, {p.x + pw, p.y + ph}, true);
    for (auto& g : q) { if (g.width > 0) dl->AddLine(at(g.x0, g.y0), at(g.x1, g.y1), g.rgba, 1.2f); else dl->AddQuadFilled(at(g.x0, g.y0), at(g.x1, g.y1), at(g.x2, g.y2), at(g.x3, g.y3), g.rgba); }
    dl->PopClipRect();
    ImGui::Dummy({pw, ph});
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 34 * ui_);
    if (ImGui::Button("Set current")) changeTables("Dimension style", [&](Tables& z) { z.dimStyle = z.dimStyles[std::size_t(dimSel_)].name; });
    ImGui::SameLine();
    static std::string name;
    ImGui::SetNextItemWidth(160 * ui_);
    ImGui::InputTextWithHint("##n", "Name for a new style", &name);
    ImGui::SameLine();
    if (ImGui::Button("New") && !name.empty()) {
      bool taken = false;
      for (auto& z : t.dimStyles) taken |= sameName(z.name, name);
      if (!taken) {
        changeTables("Dimension style", [&](Tables& z) { auto s2 = z.dimStyles[std::size_t(dimSel_)]; s2.name = name; z.dimStyles.push_back(s2); z.dimStyle = name; });
        dimSel_ = int(d().db.tables().dimStyles.size()) - 1;
        name.clear();
      }
    }
  }
  ImGui::End();
}

void DraftUi::linetypeWindow() {
  if (!linetype_) return;
  if (begin("Line Types", &linetype_, {560, 380}, ui_)) {
    Tables t = d().db.tables();
    double k = t.ltscale;
    if (numberField("Scale of all line types (LTSCALE)", k, 100 * ui_) && k > 0) changeTables("Line type scale", [&](Tables& q) { q.ltscale = k; });
    if (ImGui::BeginTable("t", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV, {0, 0})) {
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 150 * ui_);
      ImGui::TableSetupColumn("Appearance", ImGuiTableColumnFlags_WidthFixed, 170 * ui_);
      ImGui::TableSetupColumn("Description");
      ImGui::TableHeadersRow();
      for (auto& l : t.linetypes) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(l.name.c_str(), sameName(l.name, t.current.linetype), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(0)) changeTables("Line type", [&](Tables& q) { q.current.linetype = l.name; });
        ImGui::TableNextColumn();
        ImVec2 p = ImGui::GetCursorScreenPos();
        lineSample(ImGui::GetWindowDrawList(), {p.x, p.y + ImGui::GetTextLineHeight() / 2}, 160 * ui_, l.dashes);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(l.description.c_str());
      }
      ImGui::EndTable();
    }
  }
  ImGui::End();
}

void DraftUi::pointStyleWindow() {
  if (!ptype_) return;
  if (begin("Point Style", &ptype_, {300, 330}, ui_)) {
    auto& t = d().db.tables();
    for (int row = 0; row < 4; ++row)
      for (int col = 0; col < 5; ++col) {
        int m = col + row * 32;
        if (col) ImGui::SameLine();
        ImGui::PushID(m);
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float z = 44 * ui_;
        if (ImGui::InvisibleButton("m", {z, z})) changeTables("Point style", [&](Tables& k) { k.pointMode = m; });
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, {p.x + z, p.y + z}, t.pointMode == m ? IM_COL32(44, 92, 140, 255) : IM_COL32(33, 40, 48, 255), 3 * ui_);
        Tables one;
        one.pointMode = m;
        one.pointSize = double(z) * 0.55;
        Entity e;
        e.type = EType::Point;
        e.v = {{{0, 0}}};
        std::vector<Piece> q;
        display(e, one, {}, q);
        for (auto& g : q) if (g.width > 0) dl->AddLine({p.x + z / 2 + g.x0, p.y + z / 2 - g.y0}, {p.x + z / 2 + g.x1, p.y + z / 2 - g.y1}, kInk); else dl->AddRectFilled({p.x + z / 2 - 1, p.y + z / 2 - 1}, {p.x + z / 2 + 2, p.y + z / 2 + 2}, kInk);
        ImGui::PopID();
      }
    double s = t.pointSize;
    if (lengthField("Size (0 = fixed on screen)", s, 90 * ui_)) changeTables("Point size", [&](Tables& k) { k.pointSize = std::max(0.0, s); });
  }
  ImGui::End();
}

// ---- windows that go with a command -------------------------------------------------------------------------------------------------

// A sample of a hatch pattern, at a scale that gives a handful of lines.
void hatchTile(ImDrawList* dl, ImVec2 p, float z, const HatchPattern& k) {
  if (k.name == "SOLID") { dl->AddRectFilled({p.x + z * 0.06f, p.y + z * 0.06f}, {p.x + z * 0.94f, p.y + z * 0.94f}, kInk); return; }
  static std::map<std::string, std::vector<P2>> cache;
  auto [it, fresh] = cache.try_emplace(k.name);
  if (fresh) {
    Entity h;
    h.type = EType::Hatch;
    h.pattern = k.name;
    double step = 0;
    for (auto& l : k.lines) step = std::max(step, std::fabs(l.step.y));
    h.patternScale = step > 0 ? 9 / step : 1;
    h.loops = {{{{0, 0}}, {{52, 0}}, {{52, 52}}, {{0, 52}}}};
    it->second = hatchStrokes(h, 4000);
  }
  const double f = z / 52;
  for (std::size_t i = 0; i + 1 < it->second.size(); i += 2) { P2 a = it->second[i] * f, b = it->second[i + 1] * f; if (dist(a, b) < 1) b.x += 1.5; dl->AddLine({p.x + float(a.x), p.y + float(a.y)}, {p.x + float(b.x), p.y + float(b.y)}, kInk); }
}

void DraftUi::hatchWindow() {
  auto& s = ses();
  if (!s.busy() || (s.command()->name != "HATCH" && s.command()->name != "GRADIENT")) return;
  ImGui::SetNextWindowPos({areaPos_.x + areaSize_.x - 12 * ui_, areaPos_.y + 12 * ui_}, ImGuiCond_Appearing, {1, 0});
  ImGui::SetNextWindowSize({250 * ui_, 400 * ui_}, ImGuiCond_Appearing);
  if (ImGui::Begin("Hatch", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
    std::string now = s.str.count("hpname") ? s.str["hpname"] : "ANSI31";
    const bool fade = s.str["hpkind"] == "gradient";
    if (ImGui::RadioButton("Pattern", !fade)) s.str["hpkind"] = "pattern";
    ImGui::SameLine();
    if (ImGui::RadioButton("Gradient", fade)) s.str["hpkind"] = "gradient";
    if (fade) {
      Entity h;
      h.type = EType::Hatch;
      h.block = s.str["hpgrad"];
      Gradient g = gradient(h).value_or(Gradient{});
      static const struct { const char* key; const char* label; } kinds[] = {{"LINEAR", "Straight across"}, {"CYLINDER", "Light in the middle"}, {"INVCYLINDER", "Dark in the middle"}, {"SPHERICAL", "Round"}, {"INVSPHERICAL", "Round, turned out"},
          {"HEMISPHERICAL", "Half round"}, {"INVHEMISPHERICAL", "Half round, turned out"}, {"CURVED", "Curved"}, {"INVCURVED", "Curved, turned out"}};
      const float z = 52 * ui_;
      ImGui::BeginChild("g", {0, -92 * ui_}, ImGuiChildFlags_Borders);
      int col = 0;
      const int cols = std::max(1, int((ImGui::GetContentRegionAvail().x + 4 * ui_) / (z + 4 * ui_)));
      const double turn = s.remembered("hpang", 0);
      for (auto& k : kinds) {
        if (col++ % cols) ImGui::SameLine(0, 4 * ui_);
        ImGui::PushID(k.key);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("k", {z, z})) g.name = k.key;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", k.label);
        auto* dl = ImGui::GetWindowDrawList();
        Entity q;
        q.type = EType::Hatch;
        Gradient one = g;
        one.name = k.key;
        q.block = one.text();
        q.patternAngle = turn;
        q.loops = {{{{0, 0}}, {{52, 0}}, {{52, 52}}, {{0, 52}}}};
        std::vector<Piece> ps;
        DisplayOptions fine;
        fine.pixel = 0.2;
        display(q, d().db.tables(), fine, ps);
        auto at = [&](float x, float y) { return ImVec2{p.x + x * ui_, p.y + z - y * ui_}; };
        const auto smooth = std::exchange(dl->Flags, dl->Flags & ~ImDrawListFlags_AntiAliasedFill);   // thin slices need sharp edges
        dl->PushClipRect(p, {p.x + z, p.y + z}, true);
        for (auto& w : ps) if (w.width <= 0) dl->AddQuadFilled(at(w.x0, w.y0), at(w.x1, w.y1), at(w.x2, w.y2), at(w.x3, w.y3), w.rgba);
        dl->PopClipRect();
        dl->Flags = smooth;
        dl->AddRect(p, {p.x + z, p.y + z}, g.name == k.key ? kAccent : IM_COL32(70, 78, 90, 255), 0.f, g.name == k.key ? 2.f : 1.f);
        ImGui::PopID();
      }
      ImGui::EndChild();
      auto pick = [&](const char* id, std::uint32_t& c) {
        float f[3] = {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255};
        if (ImGui::ColorEdit3(id, f, ImGuiColorEditFlags_NoInputs)) c = std::uint32_t(f[0] * 255 + 0.5f) << 16 | std::uint32_t(f[1] * 255 + 0.5f) << 8 | std::uint32_t(f[2] * 255 + 0.5f);
      };
      pick("From", g.from);
      ImGui::SameLine();
      pick("to", g.to);
      ImGui::SameLine();
      if (ImGui::SmallButton("Swap")) std::swap(g.from, g.to);
      s.str["hpgrad"] = g.text();
      double an = std::round(turn * 180 / kPi * 1e6) / 1e6;
      if (numberField("Angle", an, 90 * ui_)) s.num["hpang"] = an * kPi / 180;
      ImGui::SameLine();
      if (ImGui::Button("Done")) { s.enter(); requests(); }
      ImGui::End();
      return;
    }
    ImGui::BeginChild("p", {0, -92 * ui_}, ImGuiChildFlags_Borders);
    const float z = 52 * ui_;
    int col = 0;
    const int cols = std::max(1, int((ImGui::GetContentRegionAvail().x + 4 * ui_) / (z + 4 * ui_)));
    for (auto& k : hatchPatterns()) {
      if (col++ % cols) ImGui::SameLine(0, 4 * ui_);
      ImGui::PushID(k.name.c_str());
      ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("h", {z, z})) s.str["hpname"] = k.name;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", k.name.c_str(), k.description.c_str());
      auto* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, {p.x + z, p.y + z}, IM_COL32(33, 40, 48, 255));
      if (ImGui::IsItemVisible()) {
        hatchTile(dl, p, z, k);
      }
      dl->AddRect(p, {p.x + z, p.y + z}, k.name == now ? kAccent : IM_COL32(70, 78, 90, 255), 0.f, k.name == now ? 2.f : 1.f);
      ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::Text("%s", now.c_str());
    double sc = s.remembered("hpscale", 1), an = std::round(s.remembered("hpang", 0) * 180 / kPi * 1e6) / 1e6;
    if (numberField("Scale", sc, 90 * ui_) && sc > 0) s.num["hpscale"] = sc;
    if (numberField("Angle", an, 90 * ui_)) s.num["hpang"] = an * kPi / 180;
    ImGui::SameLine();
    if (ImGui::Button("Done")) { s.enter(); requests(); }
  }
  ImGui::End();
}

// A block as a small picture with its name; true when clicked.
bool DraftUi::blockTile(const Tables& t, const std::shared_ptr<const BlockDef>& b, float z) {
  ImGui::PushID(b->name.c_str());
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool hit = ImGui::InvisibleButton("b", {z, z + 18 * ui_});
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, {p.x + z, p.y + z}, ImGui::IsItemHovered() ? IM_COL32(70, 82, 98, 255) : IM_COL32(33, 40, 48, 255), 3 * ui_);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", b->name.c_str());
  if (ImGui::IsItemVisible()) {
    // Holding on to the block keeps its address from being used for another one.
    struct Shown { std::shared_ptr<const BlockDef> of; std::vector<Piece> p; };
    static std::map<const BlockDef*, Shown> cache;
    auto [it, fresh] = cache.try_emplace(b.get());
    auto& ps = it->second.p;
    if (fresh) {
      it->second.of = b;
      Entity e;
      e.type = EType::Insert;
      e.block = b->name;
      e.v = {{{0, 0}}};
      Box2 q = boundsIn(e, t);
      if (q.valid()) {
        double px = std::max({(q.hi.x - q.lo.x) / 74, (q.hi.y - q.lo.y) / 74, 1e-9});
        DisplayOptions o;
        o.pixel = px;
        o.origin = q.center();
        display(e, t, o, ps);
        if (ps.size() > 6000) ps.resize(6000);
        for (auto& g : ps) for (float* f : {&g.x0, &g.y0, &g.x1, &g.y1, &g.x2, &g.y2, &g.x3, &g.y3}) *f = float(*f / px);
      }
    }
    const ImVec2 c{p.x + z / 2, p.y + z / 2};
    const float k = z / 84;
    for (auto& g : ps) {
      if (g.width > 0) dl->AddLine({c.x + g.x0 * k, c.y - g.y0 * k}, {c.x + g.x1 * k, c.y - g.y1 * k}, g.rgba);
      else dl->AddQuadFilled({c.x + g.x0 * k, c.y - g.y0 * k}, {c.x + g.x1 * k, c.y - g.y1 * k}, {c.x + g.x2 * k, c.y - g.y2 * k}, {c.x + g.x3 * k, c.y - g.y3 * k}, g.rgba);
    }
  }
  dl->PushClipRect({p.x, p.y + z}, {p.x + z, p.y + z + 18 * ui_}, true);
  dl->AddText({p.x + 2, p.y + z + 1}, kDim, b->name.c_str());
  dl->PopClipRect();
  ImGui::PopID();
  return hit;
}

void DraftUi::insertWindow() {
  auto& s = ses();
  if (!s.busy() || s.command()->name != "INSERT" || !s.wantsText() || !s.ask() || s.ask()->prompt != "Enter block name") return;
  ImGui::SetNextWindowPos({areaPos_.x + areaSize_.x - 12 * ui_, areaPos_.y + 12 * ui_}, ImGuiCond_Appearing, {1, 0});
  ImGui::SetNextWindowSize({300 * ui_, 440 * ui_}, ImGuiCond_Appearing);
  if (ImGui::Begin("Blocks", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
    static std::string find;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##f", "Find a block", &find);
    std::string pickName;
    const float z = 84 * ui_;
    int col = 0, shown = 0;
    const int cols = std::max(1, int(ImGui::GetContentRegionAvail().x / (z + 6 * ui_)));
    for (auto& [k, b] : d().db.tables().blocks) {
      if (k.empty() || k[0] == '*' || b->entities.empty() || (!find.empty() && lower(k).find(lower(find)) == std::string::npos)) continue;
      ++shown;
      if (col++ % cols) ImGui::SameLine(0, 6 * ui_);
      if (blockTile(d().db.tables(), b, z)) pickName = b->name;
    }
    if (!shown) ImGui::TextWrapped("%s", find.empty() ? "This drawing has no blocks yet. Select objects and use Create to make one." : "No block with that name.");
    if (!pickName.empty()) { s.text(pickName); requests(); }
  }
  ImGui::End();
}

// Multiline text, and changing any text: a box to type in, in place of the command line.
void DraftUi::textEditor() {
  auto& s = ses();
  const Ask* a = s.ask();
  const bool want = s.busy() && a && s.wantsText() && (a->prompt == "MText" || a->prompt == "Enter new text");
  if (!want) { editing_ = false; return; }
  if (!editing_) {
    editing_ = true;
    editText_ = a->prompt == "MText" ? "" : a->def;
    for (std::size_t p; (p = editText_.find("\\P")) != std::string::npos;) editText_.replace(p, 2, "\n");
    typed_.clear();
    ImGui::SetNextWindowFocus();
  }
  ImVec2 at = a->base ? toScreen(*a->base) : ImVec2(areaPos_.x + areaSize_.x / 2 - 200 * ui_, areaPos_.y + areaSize_.y / 3);
  at.x = std::clamp(at.x, areaPos_.x, std::max(areaPos_.x, areaPos_.x + areaSize_.x - 440 * ui_));
  at.y = std::clamp(at.y, areaPos_.y, std::max(areaPos_.y, areaPos_.y + areaSize_.y - 240 * ui_));
  ImGui::SetNextWindowPos(at, ImGuiCond_Appearing);
  ImGui::SetNextWindowSize({430 * ui_, 210 * ui_}, ImGuiCond_Appearing);
  bool ok = false, open = true;
  if (ImGui::Begin("Text", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    for (auto [l, t] : {std::pair("\xC3\x98", "\xC3\x98"), {"\xC2\xB0", "\xC2\xB0"}, {"\xC2\xB1", "\xC2\xB1"}, {"\xC3\x97", "\xC3\x97"}, {"\xC2\xB2", "\xC2\xB2"}}) { if (ImGui::Button(l)) editText_ += t; ImGui::SameLine(); }
    if (ImGui::Button("Field")) field_.open = true;
    ImGui::SetItemTooltip("Put in a date, the sheet's name and so on");
    ImGui::SameLine();
    ImGui::TextDisabled("Ctrl+Enter when done");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ok = ImGui::InputTextMultiline("##t", &editText_, {-FLT_MIN, -34 * ui_}, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine * 0);
    const bool ctrlEnter = ImGui::IsItemActive() && ImGui::GetIO().KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    ok = ok || ctrlEnter;
    if (ImGui::Button("OK", {80 * ui_, 0})) ok = true;
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {80 * ui_, 0})) open = false;
  }
  ImGui::End();
  if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) open = false;
  if (ok) {
    std::string t = editText_;
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
    for (std::size_t p; (p = t.find('\n')) != std::string::npos;) t.replace(p, 1, "\\P");
    editing_ = false;
    const bool one = a->prompt == "Enter new text";
    s.text(t);
    if (one && s.busy()) s.enter();
    requests();
  } else if (!open) { editing_ = false; s.escape(); requests(); }
}

namespace {
// What can be asked about an object, as a number or as words.
struct Trait { const char* name; std::function<std::optional<double>(const Entity&)> number; std::function<std::optional<std::string>(const Entity&)> words; };
const std::vector<Trait>& traits() {
  using N = std::optional<double>;
  using W = std::optional<std::string>;
  auto curve = [](const Entity& e) { return e.isCurve() && e.type != EType::XLine && e.type != EType::Ray; };
  auto lettered = [](const Entity& e) { return e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef; };
  static const std::vector<Trait> all{
      {"Color", {}, [](const Entity& e) -> W { return colorName(e.props); }},
      {"Layer", {}, [](const Entity& e) -> W { return e.props.layer; }},
      {"Linetype", {}, [](const Entity& e) -> W { return e.props.linetype; }},
      {"Line weight", {}, [](const Entity& e) -> W { const int w = e.props.lineweight; return w == kLwByLayer ? "ByLayer" : w == kLwByBlock ? "ByBlock" : w == kLwDefault ? "Default" : formatLength(w / 100.0, 2, 2, true) + " mm"; }},
      {"Length", [curve](const Entity& e) -> N { if (!curve(e)) return {}; return length(e); }, {}},
      {"Area", [curve](const Entity& e) -> N { if (!curve(e) || !isClosed(e)) return {}; return area(e); }, {}},
      {"Radius", [](const Entity& e) -> N { if (e.type != EType::Circle && e.type != EType::Arc) return {}; return e.radius; }, {}},
      {"Closed", {}, [curve](const Entity& e) -> W { if (!curve(e)) return {}; return isClosed(e) ? "Yes" : "No"; }},
      {"Contents", {}, [lettered](const Entity& e) -> W { if (!lettered(e) && e.type != EType::Dimension && e.type != EType::Leader) return {}; return e.text; }},
      {"Text height", [lettered](const Entity& e) -> N { if (!lettered(e)) return {}; return e.height; }, {}},
      {"Style", {}, [lettered](const Entity& e) -> W { if (!lettered(e) && e.type != EType::Dimension && e.type != EType::Leader) return {}; return e.style; }},
      {"Rotation", [lettered](const Entity& e) -> N { if (!lettered(e) && e.type != EType::Insert) return {}; return norm2pi(e.rotation) * 180 / kPi; }, {}},
      {"Block name", {}, [](const Entity& e) -> W { if (e.type != EType::Insert) return {}; return e.block; }},
      {"X scale", [](const Entity& e) -> N { if (e.type != EType::Insert) return {}; return e.sx; }, {}},
      {"Pattern", {}, [](const Entity& e) -> W { if (e.type != EType::Hatch) return {}; return e.pattern; }},
      {"Pattern scale", [](const Entity& e) -> N { if (e.type != EType::Hatch) return {}; return e.patternScale; }, {}},
  };
  return all;
}
// "*wall*": a star stands for anything.
bool like(const std::string& p, const std::string& s, std::size_t i = 0, std::size_t k = 0) {
  for (; i < p.size(); ++i, ++k) {
    if (p[i] == '*') { for (std::size_t q = k; q <= s.size(); ++q) if (like(p, s, i + 1, q)) return true; return false; }
    if (k >= s.size() || (p[i] != '?' && p[i] != s[k])) return false;
  }
  return k == s.size();
}
}  // namespace

// Which kinds of objects a click or a window can pick, from now on.
void DraftUi::kindsPopup() {
  if (!ImGui::BeginPopup("kinds")) return;
  auto& k = ses().kinds;
  static const struct { const char* label; std::vector<EType> types; } all[] = {
      {"Lines", {EType::Line, EType::XLine, EType::Ray}}, {"Polylines", {EType::Polyline}}, {"Circles, arcs, ellipses", {EType::Circle, EType::Arc, EType::Ellipse}}, {"Splines", {EType::Spline}},
      {"Text", {EType::Text, EType::MText, EType::AttDef}}, {"Dimensions, leaders", {EType::Dimension, EType::Leader}}, {"Hatches, fills", {EType::Hatch, EType::Solid, EType::Wipeout}}, {"Blocks, attached drawings", {EType::Insert}},
      {"Points", {EType::Point}}, {"Pictures", {EType::Image}}, {"Viewports", {EType::Viewport}}};
  ImGui::TextDisabled("Clicks and windows pick only these");
  if (ImGui::Checkbox("Everything", [&] { static bool on; on = k.empty(); return &on; }())) k.clear();
  ImGui::Separator();
  for (auto& a : all) {
    bool on = !k.empty() && k.count(a.types[0]);
    if (ImGui::Checkbox(a.label, &on)) for (EType t : a.types) { if (on) k.insert(t); else k.erase(t); }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { k.clear(); k.insert(a.types.begin(), a.types.end()); }
    ImGui::SetItemTooltip("Right-click for only this");
  }
  ImGui::Separator();
  if (ImGui::Button("Quick select...")) qselect_ = true, ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void DraftUi::selectWindow() {
  if (!qselect_) return;
  if (begin("Quick Select", &qselect_, {380, 330}, ui_)) {
    static int type = -1, prop = 0, op = 0;
    static std::string value;
    static bool inside = false, exclude = false, append = false;
    auto& db = d().db;
    std::vector<Id> pool;
    if (inside && !ses().selection.empty()) pool.assign(ses().selection.begin(), ses().selection.end());
    else pool = db.order();
    std::erase_if(pool, [&](Id i) { return !db.get(i) || !db.editable(i); });
    std::map<EType, int> n;
    for (Id i : pool) n[db.get(i)->type]++;
    const float w = 220 * ui_;
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Apply to", inside ? "Current selection" : "Entire drawing")) {
      if (ImGui::Selectable("Entire drawing", !inside)) inside = false;
      if (ImGui::Selectable("Current selection", inside, ses().selection.empty() ? ImGuiSelectableFlags_Disabled : 0)) inside = true;
      ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Object type", type < 0 ? "Multiple" : kind(EType(type)))) {
      if (ImGui::Selectable("Multiple", type < 0)) type = -1;
      for (auto& [k, c] : n) if (ImGui::Selectable((std::string(kind(k)) + " (" + std::to_string(c) + ")").c_str(), type == int(k))) type = int(k);
      ImGui::EndCombo();
    }
    std::erase_if(pool, [&](Id i) { return type >= 0 && int(db.get(i)->type) != type; });
    auto& all = traits();
    auto has = [&](const Trait& t) { for (Id i : pool) if (t.number ? bool(t.number(*db.get(i))) : bool(t.words(*db.get(i)))) return true; return false; };
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Property", all[std::size_t(prop)].name, ImGuiComboFlags_HeightLarge)) {
      for (std::size_t i = 0; i < all.size(); ++i) if (has(all[i]) && ImGui::Selectable(all[i].name, prop == int(i))) prop = int(i), value.clear(), op = 0;
      ImGui::EndCombo();
    }
    const Trait& t = all[std::size_t(prop)];
    static const char* ops[] = {"= Equals", "<> Not equal", "> Greater than", "< Less than", "* Matches", "Select all"};
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Operator", ops[op])) {
      for (int i = 0; i < 6; ++i) if ((t.number || (i != 2 && i != 3)) && (t.words || i != 4) && ImGui::Selectable(ops[i], op == i)) op = i;
      ImGui::EndCombo();
    }
    if (op != 5) {
      ImGui::SetNextItemWidth(w);
      if (t.words && op != 4) {
        std::map<std::string, int> have;
        for (Id i : pool) if (auto v = t.words(*db.get(i)); v && have.size() < 400) have[*v]++;
        if (ImGui::BeginCombo("Value", value.empty() ? "Pick one" : value.c_str(), ImGuiComboFlags_HeightLarge)) {
          for (auto& [v, c] : have) { ImGui::PushID(v.c_str()); if (ImGui::Selectable((v.substr(0, 60) + "  (" + std::to_string(c) + ")").c_str(), v == value)) value = v; ImGui::PopID(); }
          ImGui::EndCombo();
        }
      } else ImGui::InputTextWithHint("Value", t.words ? "*wall*, a star for anything" : "", &value);
    }
    if (ImGui::RadioButton("Include in the selection", !exclude)) exclude = false;
    if (ImGui::RadioButton("Exclude from the selection", exclude)) exclude = true;
    ImGui::Checkbox("Add to the current selection", &append);
    if (ImGui::Button("Select", {100 * ui_, 0})) {
      const auto number = parseLength(value);
      if (t.number && op != 5 && !number) print("Enter a number to compare with.");
      else {
        std::set<Id> got = append ? ses().selection : std::set<Id>{};
        int k = 0;
        for (Id i : pool) {
          const Entity& e = *db.get(i);
          bool yes = false;
          if (op == 5) yes = true;
          else if (t.number) {
            if (auto v = t.number(e)) { const double tol = 1e-6 * (1 + std::fabs(*number)); yes = op == 0 ? std::fabs(*v - *number) <= tol : op == 1 ? std::fabs(*v - *number) > tol : op == 2 ? *v > *number + tol : *v < *number - tol; }
            else if (type < 0) continue;
          } else if (auto v = t.words(e)) yes = op == 4 ? like(lower(value), lower(*v)) : sameName(*v, value) == (op == 0);
          else if (type < 0) continue;
          if (yes != exclude) got.insert(i), ++k;
        }
        ses().selection = got;
        hot_.clear();
        print(std::to_string(k) + " item(s) selected.");
      }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d object(s) of this type", int(pool.size()));
  }
  ImGui::End();
}

// ---- attached drawings and pictures -----------------------------------------------------------------------------------

void DraftUi::referencesWindow() {
  if (!refs_) return;
  if (begin("External References", &refs_, {720, 320}, ui_)) {
    auto& db = d().db;
    auto& s = ses();
    static std::string sel;
    static bool picture = false;
    if (iconButton("a", "XATTACH", "Attach drawing", {140 * ui_, 26 * ui_}, false, "", 2)) attachXref(false);
    ImGui::SameLine();
    if (iconButton("o", "XATTACH", "As overlay", {112 * ui_, 26 * ui_}, false, "Overlays are left out when this drawing is attached to another", 2)) attachXref(true);
    ImGui::SameLine();
    if (iconButton("i", "IMAGE", "Add picture", {118 * ui_, 26 * ui_}, false, "", 2)) attachPicture();
    ImGui::SameLine();
    if (iconButton("r", "REGEN", "Reload all", {108 * ui_, 26 * ui_}, false, "", 2)) { canvas_.forgetPictures(); if (loadXref(d(), "*")) print("Attached drawings loaded again."); }
    std::map<std::string, int> uses, pics;
    std::vector<std::string> spaces{""};
    for (auto& l : db.tables().layouts) spaces.push_back(l.name);
    for (auto& sp : spaces) for (Id i : db.orderOf(sp)) { auto* e = db.get(i); if (e->type == EType::Insert) uses[lower(e->block)]++; else if (e->type == EType::Image) pics[e->text]++; }
    if (ImGui::BeginTable("t", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable, {0, -34 * ui_})) {
      for (const char* h : {"Name", "Status", "Kind", "Used", "File"}) ImGui::TableSetupColumn(h, h[0] == 'F' ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed, h[0] == 'N' ? 150 * ui_ : 90 * ui_);
      ImGui::TableHeadersRow();
      auto line = [&](const std::string& name, const char* status, const char* k, int used, const std::string& file, bool pic) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID((k + name).c_str());
        if (ImGui::Selectable(name.c_str(), sel == name && picture == pic, ImGuiSelectableFlags_SpanAllColumns)) sel = name, picture = pic;
        ImGui::PopID();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(status);
        ImGui::TableNextColumn(); ImGui::TextUnformatted(k);
        ImGui::TableNextColumn(); ImGui::Text("%d", used);
        ImGui::TableNextColumn(); ImGui::TextUnformatted(file.c_str());
      };
      for (auto& [n, b] : db.tables().blocks) if (!b->path.empty() && !fromXref(b->name)) line(b->name, b->unloaded ? "Unloaded" : b->entities.empty() ? "Not found" : "Loaded", pdfPage(b->path) ? "PDF" : b->overlay ? "Overlay" : "Drawing", uses[lower(b->name)], b->path, false);
      for (auto& [f, c] : pics) line(f.substr(f.find_last_of("/\\") + 1), findFile(f, d().folder).empty() ? "Not found" : "Loaded", "Picture", c, f, true);
      ImGui::EndTable();
    }
    auto* b = picture ? nullptr : db.tables().block(sel);
    auto act = [&](const char* key) {
      if (s.busy()) s.escape();
      print(std::string("Command: -XREF ") + key + " " + sel);
      s.start("-XREF");
      s.text(key);
      if (s.busy()) s.text(sel);
      requests();
    };
    ImGui::BeginDisabled(!b || b->path.empty());
    if (ImGui::Button("Reload")) act("Reload");
    ImGui::SameLine();
    if (ImGui::Button("Unload")) act("Unload");
    ImGui::SameLine();
    if (ImGui::Button("Bind")) act("Bind");
    ImGui::SetItemTooltip("Make it an ordinary block of this drawing");
    ImGui::SameLine();
    if (ImGui::Button("Detach")) act("Detach");
    ImGui::SameLine();
    if (ImGui::Button("Open")) if (std::string f = findFile(b->path, d().folder); !f.empty()) { if (auto pg = pdfPage(f)) openWithSystem(pg->first); else open(f); }
    ImGui::SameLine();
    if (ImGui::Button("Insert again")) { s.str["insname"] = sel; run("INSERT;"); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(sel.empty() || (!picture && !b));
    if (ImGui::Button("Find file...")) {
      if (picture) {
        std::string f = openFileDialog("Where is this picture?", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga", "gif"}}});
        if (!f.empty()) edit("Picture file", [&] {
          for (auto& sp : spaces) for (Id i : std::vector<Id>(db.orderOf(sp))) if (auto* e = db.get(i); e->type == EType::Image && e->text.substr(e->text.find_last_of("/\\") + 1) == sel) { Entity k = *e; k.text = written(f); db.set(i, k); }
        });
      } else {
        std::string f = openFileDialog("Where is this drawing?", {{"Drawings", {"dwg", "dxf", "akd", "pdf"}}});
        if (auto was = pdfPage(b->path); was && pdfPage(f)) f = pdfPath(f, was->second);
        if (!f.empty()) {
          changeTables("Drawing file", [&](Tables& t) { if (auto* q = t.block(sel)) { BlockDef k = *q; k.path = written(f); t.blocks[k.name] = std::make_shared<const BlockDef>(k); } });
          loadXref(d(), sel);
        }
      }
    }
    ImGui::EndDisabled();
  }
  ImGui::End();
}

void DraftUi::viewsWindow() {
  if (!viewlist_) return;
  if (begin("Views", &viewlist_, {340, 300}, ui_)) {
    static std::string name, sel;
    ImGui::SetNextItemWidth(200 * ui_);
    ImGui::InputTextWithHint("##n", "Name for what you see now", &name);
    ImGui::SameLine();
    ImGui::BeginDisabled(name.empty());
    if (ImGui::Button("Save view")) { request({"viewsave", name, {}}); sel = name; name.clear(); }
    ImGui::EndDisabled();
    if (ImGui::BeginChild("l", {0, -34 * ui_}, ImGuiChildFlags_Borders)) {
      const auto vs = d().db.tables().views;
      if (vs.empty()) ImGui::TextDisabled("No views are saved yet.");
      for (auto& v : vs) {
        if (ImGui::Selectable((v.name + "##" + v.name).c_str(), sel == v.name, ImGuiSelectableFlags_AllowDoubleClick)) { sel = v.name; if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) request({"viewgo", sel, {}}); }
        ImGui::SameLine(210 * ui_);
        ImGui::TextDisabled("%s", v.space.empty() ? "Model" : v.space.c_str());
      }
    }
    ImGui::EndChild();
    const bool have = std::any_of(d().db.tables().views.begin(), d().db.tables().views.end(), [&](auto& v) { return v.name == sel; });
    ImGui::BeginDisabled(!have);
    if (ImGui::Button("Go to it", {90 * ui_, 0})) request({"viewgo", sel, {}});
    ImGui::SameLine();
    if (ImGui::Button("Delete", {80 * ui_, 0})) changeTables("Delete view", [&](Tables& t) { std::erase_if(t.views, [&](auto& v) { return v.name == sel; }); });
    ImGui::EndDisabled();
  }
  ImGui::End();
}

void DraftUi::tableWindow() {
  if (!table_) return;
  if (begin("Table", &table_, {680, 380}, ui_)) {
    if (tableCells_.empty()) tableCells_.assign(4, std::vector<std::string>(3));
    int rows = int(tableCells_.size()), cols = int(tableCells_[0].size());
    ImGui::SetNextItemWidth(100 * ui_);
    if (ImGui::InputInt("Rows", &rows)) tableCells_.resize(std::size_t(std::clamp(rows, 1, 200)), std::vector<std::string>(std::size_t(cols)));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100 * ui_);
    if (ImGui::InputInt("Columns", &cols)) for (auto& r : tableCells_) r.resize(std::size_t(std::clamp(cols, 1, 40)));
    ImGui::SameLine();
    lengthField("Column width", tableCol_, 70 * ui_);
    ImGui::SameLine();
    lengthField("Row height", tableRow_, 70 * ui_);
    cols = int(tableCells_[0].size());
    if (ImGui::BeginTable("c", cols, ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX, {0, -36 * ui_})) {
      for (std::size_t r = 0; r < tableCells_.size(); ++r) {
        ImGui::TableNextRow();
        for (std::size_t c = 0; c < tableCells_[r].size(); ++c) {
          ImGui::TableNextColumn();
          ImGui::PushID(int(r * 100 + c));
          ImGui::SetNextItemWidth(std::max(110 * ui_, ImGui::GetContentRegionAvail().x));
          ImGui::InputText("##c", &tableCells_[r][c]);
          ImGui::PopID();
        }
      }
      ImGui::EndTable();
    }
    if (ImGui::Button("Place in the drawing") && tableCol_ > 0 && tableRow_ > 0) {
      std::string all;
      for (auto& r : tableCells_) { for (std::size_t c = 0; c < r.size(); ++c) all += (c ? "\t" : "") + r[c]; all += "\n"; }
      table_ = false;
      ses().str["tablecells"] = all;
      ses().num["tablecol"] = tableCol_;
      ses().num["tablerow"] = tableRow_;
      run("-TABLE");
    }
    ImGui::SameLine();
    if (ImGui::Button("Paste cells")) {
      if (const char* c = ImGui::GetClipboardText()) {
        std::vector<std::vector<std::string>> g{{""}};
        for (; *c; ++c) { if (*c == '\t') g.back().push_back(""); else if (*c == '\n') { if (c[1]) g.push_back({""}); } else if (*c != '\r') g.back().back() += *c; }
        std::size_t w = 1;
        for (auto& r : g) w = std::max(w, r.size());
        for (auto& r : g) r.resize(std::min<std::size_t>(w, 40));
        if (g.size() > 200) g.resize(200);
        tableCells_ = g;
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) tableCells_.clear();
    ImGui::SameLine();
    ImGui::TextDisabled("Paste cells takes a range copied from Excel.");
  }
  ImGui::End();
}

void DraftUi::layoutWindow() {
  if (!pagesetup_) return;
  if (begin("Page Setup", &pagesetup_, {380, 260}, ui_)) {
    auto& t = d().db.tables();
    const LayoutDef* l = nullptr;
    for (auto& q : t.layouts) if (q.name == d().shown()) l = &q;
    if (!l) ImGui::TextWrapped("Open a layout tab first; the model has no sheet.");
    else {
      LayoutDef k = *l;
      bool c = false;
      static const struct { const char* n; double w, h; } ps[] = {{"A4", 297, 210}, {"A3", 420, 297}, {"A2", 594, 420}, {"A1", 841, 594}, {"A0", 1189, 841}, {"Letter", 279.4, 215.9}, {"Tabloid", 431.8, 279.4}, {"Arch D", 914.4, 609.6}};
      ImGui::SetNextItemWidth(180 * ui_);
      if (ImGui::BeginCombo("Paper", k.paper.c_str())) { for (auto& q : ps) if (ImGui::Selectable(q.n, k.paper == q.n)) { bool land = k.width >= k.height; k.paper = q.n; k.width = land ? q.w : q.h; k.height = land ? q.h : q.w; c = true; } ImGui::EndCombo(); }
      int land = k.width >= k.height;
      if (ImGui::RadioButton("Landscape", land == 1) && !land) std::swap(k.width, k.height), c = true;
      ImGui::SameLine();
      if (ImGui::RadioButton("Portrait", land == 0) && land) std::swap(k.width, k.height), c = true;
      if (numberField("Width, mm", k.width, 100 * ui_)) k.paper = "Custom", c = true;
      if (numberField("Height, mm", k.height, 100 * ui_)) k.paper = "Custom", c = true;
      ImGui::SetNextItemWidth(180 * ui_);
      if (ImGui::BeginCombo("Plot colours", k.plotStyle.c_str())) { for (auto* q : {"Colour", "Monochrome", "Grey"}) if (ImGui::Selectable(q, k.plotStyle == q)) k.plotStyle = q, c = true; ImGui::EndCombo(); }
      if (c && k.width > 1 && k.height > 1) changeTables("Page setup", [&](Tables& q) { for (auto& z : q.layouts) if (z.name == k.name) z = k; });
    }
  }
  ImGui::End();
}

// ---- help, history, closing ----------------------------------------------------------------------------------------------------------

void DraftUi::helpWindow() {
  if (!help_) return;
  if (begin("Commands", &help_, {640, 480}, ui_)) {
    if (ImGui::BeginTabBar("t")) {
      if (ImGui::BeginTabItem("Commands")) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##f", "Find a command", &helpFilter_);
        if (ImGui::BeginTable("c", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthFixed, 160 * ui_);
          ImGui::TableSetupColumn("Short", ImGuiTableColumnFlags_WidthFixed, 110 * ui_);
          ImGui::TableSetupColumn("What it does");
          ImGui::TableHeadersRow();
          std::string f = lower(helpFilter_), go;
          for (auto& c : Commands::instance().all()) {
            std::string al;
            for (auto& a : c.aliases) al += (al.empty() ? "" : ", ") + a;
            if (!f.empty() && lower(c.name + " " + al + " " + c.help).find(f) == std::string::npos) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(c.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) go = c.name;
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(al.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(c.help.c_str());
          }
          ImGui::EndTable();
          if (!go.empty()) { help_ = false; run(go); }
        }
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Keys")) {
        static const char* keys[][2] = {{"Space, Enter", "Finish or repeat the last command"}, {"Esc", "Cancel"}, {"F1", "This window"}, {"F2", "Command history"}, {"F3", "Object snap"}, {"F7", "Grid"}, {"F8", "Ortho"}, {"F9", "Snap to spacing"},
            {"F10", "Polar tracking"}, {"F11", "Object snap tracking"}, {"F12", "Dynamic input"}, {"Ctrl+N, O, S, P", "New, open, save, plot"}, {"Ctrl+Shift+S", "Save as"}, {"Ctrl+Z, Y", "Undo, redo"}, {"Ctrl+X, C, V", "Cut, copy, paste"},
            {"Ctrl+Shift+C, V", "Copy with base point, paste as block"}, {"Ctrl+A", "Select all"}, {"Ctrl+0", "Clean screen"}, {"Ctrl+1", "Properties"}, {"Ctrl+9", "Smaller command line"}, {"Ctrl+Tab", "Next drawing"}, {"Tab", "From length to angle while typing"},
            {"Wheel", "Zoom"}, {"Wheel drag", "Pan"}, {"Wheel double-click", "Zoom extents"}, {"Shift + right-click", "Menu with one-time snaps"}, {"Drag left to right", "Select what is wholly inside"}, {"Drag right to left", "Select what is touched"}, {"Shift + click", "Take out of the selection"}};
        if (ImGui::BeginTable("k", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) {
          for (auto& k : keys) { ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(k[0]); ImGui::TableNextColumn(); ImGui::TextUnformatted(k[1]); }
          ImGui::EndTable();
        }
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
}

void DraftUi::historyWindow() {
  if (!textscr_) return;
  if (begin("Command History", &textscr_, {620, 440}, ui_)) {
    if (ImGui::Button("Copy all")) { std::string a; for (auto& l : log_) a += l + "\n"; ImGui::SetClipboardText(a.c_str()); }
    ImGui::BeginChild("h", {0, 0}, ImGuiChildFlags_Borders);
    ImGuiListClipper c;
    c.Begin(int(log_.size()));
    while (c.Step()) for (int i = c.DisplayStart; i < c.DisplayEnd; ++i) ImGui::TextUnformatted(log_[std::size_t(i)].c_str());
    if (logToEnd_) ImGui::SetScrollHereY(1), logToEnd_ = false;
    ImGui::EndChild();
  }
  ImGui::End();
}

void DraftUi::closeWindow() {
  if (closing_ >= int(docs_.size())) closing_ = -1;
  if (closing_ < 0 && !quitting_) return;
  ImGui::OpenPopup("Save changes?");
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  if (ImGui::BeginPopupModal("Save changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
    if (quitting_) {
      int next = -1;
      for (int i = 0; i < int(docs_.size()); ++i) if (docs_[std::size_t(i)]->dirty()) { next = i; break; }
      if (next < 0) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); quitting_ = false; host_.leave(); return; }
      cur_ = next;
    } else cur_ = closing_;
    ImGui::Text("Save changes to %s?", d().name.c_str());
    ImGui::Spacing();
    if (ImGui::Button("Save", {90 * ui_, 0})) {
      if (save(false)) { if (!quitting_) { closeDrawing(closing_); closing_ = -1; ImGui::CloseCurrentPopup(); } }
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't save", {90 * ui_, 0})) { if (quitting_) letGo_.push_back({std::size_t(cur_), d().saved}), d().saved = d().db.change(); else { closeDrawing(closing_); closing_ = -1; ImGui::CloseCurrentPopup(); } }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {90 * ui_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      for (auto& [i, was] : letGo_) if (i < docs_.size()) docs_[i]->saved = was;  // still unsaved after all
      letGo_.clear();
      closing_ = -1; quitting_ = false; ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void DraftUi::windows() {
  layerWindow();
  draftingSettings();
  dimStyleWindow();
  textStyleWindow();
  linetypeWindow();
  optionsWindow();
  unitsWindow();
  pointStyleWindow();
  helpWindow();
  historyWindow();
  hatchWindow();
  insertWindow();
  textEditor();
  selectWindow();
  tableWindow();
  layoutWindow();
  referencesWindow();
  viewsWindow();
  settingsByName();
  pdfWindow();
  fieldWindow();
  parametersWindow();
  spellWindow();
  sheetWindow();
  routinesWindow();
  messageWindow();
  designCenter();
  toolPalettes();
  plotWindow();
  closeWindow();
  // Quick properties beside a new selection
  if (prefs_.qp && !ses().busy() && !ses().selection.empty() && !prefs_.properties) {
    Box2 b;
    int n = 0;
    for (Id i : ses().selection) { b.add(d().db.box(i)); if (++n > 200) break; }
    ImVec2 p = toScreen(b.hi);
    p.x = std::clamp(p.x + 14 * ui_, areaPos_.x, areaPos_.x + areaSize_.x - 230 * ui_);
    p.y = std::clamp(p.y, areaPos_.y, areaPos_.y + areaSize_.y - 110 * ui_);
    ImGui::SetNextWindowPos(p);
    if (ImGui::Begin("##qp", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
      Id one = *ses().selection.begin();
      Entity e = *d().db.get(one);
      ImGui::Text("%s%s", kind(e.type), n > 1 ? " and more" : "");
      auto all = [&](std::function<void(Entity&)> f) { edit("Properties", [&] { for (Id i : ses().selection) if (d().db.editable(i)) { Entity k = *d().db.get(i); f(k); d().db.set(i, k); } }); };
      if (colorCombo("Color", e.props, 140 * ui_, true)) all([&](Entity& k) { k.props.color = e.props.color; k.props.trueColor = e.props.trueColor; });
      if (layerPicker("Layer", e.props.layer, 140 * ui_)) all([&](Entity& k) { k.props.layer = e.props.layer; });
      if (linetypeCombo("Linetype", e.props.linetype, 140 * ui_, true)) all([&](Entity& k) { k.props.linetype = e.props.linetype; });
      if (e.isCurve()) ImGui::Text("Length  %s", ses().len(length(e)).c_str());
    }
    ImGui::End();
  }
}

}  // namespace ak::app
