#include "layers_panel.hpp"
#include "prop_rows.hpp"
#include "materials_panel.hpp"

#include <akriti/layers.hpp>
#include <akriti/materials.hpp>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <utility>

namespace ak::app {

namespace {

ImU32 u32(const Color& c, int a = 255) { return IM_COL32(c.r, c.g, c.b, a); }

bool pickColor(const char* id, Color& c) {
  float f[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
  bool ch = false;
  ImGui::PushID(id);
  // The colours fabrication drawings use most, then any colour.
  static const Color quick[] = {{0, 0, 0}, {127, 127, 127}, {190, 190, 190}, {255, 255, 255}, {200, 0, 0}, {255, 127, 0},
                                {255, 200, 0}, {0, 140, 60}, {0, 170, 200}, {0, 70, 200}, {120, 0, 170}, {150, 80, 30}};
  for (int i = 0; i < 12; ++i) {
    ImGui::PushID(i);
    if (i % 6) ImGui::SameLine(0, 4);
    if (ImGui::ColorButton("##q", ImVec4(quick[i].r / 255.f, quick[i].g / 255.f, quick[i].b / 255.f, 1), ImGuiColorEditFlags_NoTooltip, {26, 20})) {
      c = quick[i];
      ch = true;
      ImGui::CloseCurrentPopup();
    }
    ImGui::PopID();
  }
  if (ImGui::ColorPicker3("##pick", f, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview)) {
    c = Color{std::uint8_t(std::lround(f[0] * 255)), std::uint8_t(std::lround(f[1] * 255)), std::uint8_t(std::lround(f[2] * 255)), 255};
    ch = true;
  }
  ImGui::PopID();
  return ch;
}

// A small button that is only a picture; the picture is drawn by the caller in the returned box.
struct Icon {
  bool clicked, right;
  ImVec2 a, b, c;   // box corners and centre
};
Icon icon(const char* id, float w = 0) {
  float h = ImGui::GetTextLineHeight() + 2;
  if (w <= 0) w = std::max(h, ImGui::GetContentRegionAvail().x);
  Icon k;
  k.a = ImGui::GetCursorScreenPos();
  k.clicked = ImGui::InvisibleButton(id, {w, h});
  k.right = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  k.b = {k.a.x + w, k.a.y + h};
  k.c = {(k.a.x + k.b.x) / 2, (k.a.y + k.b.y) / 2};
  if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRectFilled(k.a, k.b, IM_COL32(255, 255, 255, 28), 3);
  return k;
}

void bulb(ImVec2 c, float s, int state) {   // 0 off, 1 on, 2 on but its parent is off
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImU32 on = IM_COL32(255, 205, 60, 255), off = IM_COL32(120, 124, 132, 255), half = IM_COL32(150, 130, 70, 255);
  ImU32 k = state == 1 ? on : state == 2 ? half : off;
  ImVec2 b{c.x, c.y - s * 0.12f};
  if (state) d->AddCircleFilled(b, s * 0.32f, k, 16);
  else d->AddCircle(b, s * 0.30f, k, 16, 1.4f);
  d->AddRectFilled({c.x - s * 0.13f, c.y + s * 0.22f}, {c.x + s * 0.13f, c.y + s * 0.42f}, k, 1);
}

void padlock(ImVec2 c, float s, int state) {  // 0 open, 1 locked, 2 open but its parent is locked
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImU32 k = state == 1 ? IM_COL32(235, 150, 60, 255) : state == 2 ? IM_COL32(160, 120, 80, 255) : IM_COL32(110, 114, 122, 255);
  float w = s * 0.28f;
  float lift = state ? 0 : -s * 0.10f;
  d->PathArcTo({c.x + (state ? 0 : w * 0.9f), c.y - s * 0.04f + lift}, w * 0.62f, 3.14159f, 6.28318f, 10);
  d->PathStroke(k, 1.6f);
  d->AddRectFilled({c.x - w, c.y - s * 0.02f}, {c.x + w, c.y + s * 0.36f}, k, 1.5f);
}

void swatch(const Icon& k, const Color& c) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  float h = (k.b.y - k.a.y) * 0.34f;
  ImVec2 a{k.c.x - h * 1.5f, k.c.y - h}, b{k.c.x + h * 1.5f, k.c.y + h};
  d->AddRectFilled(a, b, u32(c), 2);
  d->AddRect(a, b, IM_COL32(210, 210, 210, 160), 2);
}

void diamond(const Icon& k, const Color& c) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  float h = (k.b.y - k.a.y) * 0.38f;
  d->AddQuadFilled({k.c.x, k.c.y - h}, {k.c.x + h, k.c.y}, {k.c.x, k.c.y + h}, {k.c.x - h, k.c.y}, u32(c));
  d->AddQuad({k.c.x, k.c.y - h}, {k.c.x + h, k.c.y}, {k.c.x, k.c.y + h}, {k.c.x - h, k.c.y}, IM_COL32(210, 210, 210, 180));
}

void check(const Icon& k, bool on) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  float s = (k.b.y - k.a.y) * 0.30f;
  if (!on) {
    d->AddCircle(k.c, s * 0.35f, IM_COL32(110, 114, 122, 120), 10, 1);
    return;
  }
  ImVec2 p[3] = {{k.c.x - s, k.c.y}, {k.c.x - s * 0.25f, k.c.y + s * 0.8f}, {k.c.x + s, k.c.y - s * 0.8f}};
  d->AddPolyline(p, 3, IM_COL32(120, 215, 120, 255), 2.2f);
}

// A line in a pattern, as wide as the pen would be at a readable size.
void sampleLine(ImVec2 a, ImVec2 b, const Linetype& lt, float width, ImU32 c) {
  ImDrawList* d = ImGui::GetWindowDrawList();
  double pxPerMm = 3.2;
  for (auto& p : dashPath({{0, 0, 0}, {(b.x - a.x) / pxPerMm, 0, 0}}, lt.dashes, 1)) {
    float x0 = a.x + float(p.front().x * pxPerMm), x1 = a.x + float(p.back().x * pxPerMm);
    d->AddLine({x0, a.y}, {std::max(x1, x0 + 1.5f), a.y}, c, width);
  }
}

float penPixels(double w) { return w < 0 ? 0.f : std::max(1.f, float((w == 0 ? 0.25 : w) * 4)); }

}  // namespace

bool printWidthList(double current, double& picked) {
  bool done = false;
  ImGui::BeginChild("widths", {200, ImGui::GetTextLineHeightWithSpacing() * 14});
  for (double w : standardPrintWidths()) {
    ImGui::PushID(int(w * 100000));
    ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##w", std::abs(w - current) < 1e-9, 0, {190, 0})) picked = w, done = true;
    float h = ImGui::GetTextLineHeight();
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddText({at.x + 4, at.y}, ImGui::GetColorU32(ImGuiCol_Text), printWidthText(w).c_str());
    if (w >= 0) d->AddLine({at.x + 80, at.y + h / 2}, {at.x + 184, at.y + h / 2}, ImGui::GetColorU32(ImGuiCol_Text), penPixels(w));
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::Separator();
  static float own = 0.25f;
  ImGui::SetNextItemWidth(80);
  ImGui::InputFloat("mm", &own, 0, 0, "%.3f");
  ImGui::SameLine();
  if (ImGui::Button("Use") && own > 0) picked = std::min(own, 50.f), done = true;
  if (done) ImGui::CloseCurrentPopup();
  return done;
}

bool linetypeList(const Document& doc, const std::string& current, std::string& picked) {
  bool done = false;
  auto one = [&](const Linetype& lt) {
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushID(lt.name.c_str());
    if (ImGui::Selectable("##l", lt.name == current, 0, {230, 0})) picked = lt.name, done = true;
    float h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddText({at.x + 4, at.y}, ImGui::GetColorU32(ImGuiCol_Text), lt.name.c_str());
    sampleLine({at.x + 110, at.y + h / 2}, {at.x + 224, at.y + h / 2}, lt, 1.6f, ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::PopID();
  };
  for (auto& lt : standardLinetypes()) one(lt);
  if (!doc.state().linetypes.empty()) ImGui::Separator();
  for (auto& lt : doc.state().linetypes) one(lt);
  if (done) ImGui::CloseCurrentPopup();
  return done;
}

void LayersPanel::run(const std::function<void()>& f) {
  try {
    f();
  } catch (const std::exception& e) {
    print_(std::string("Layers: ") + e.what());
  }
}

std::vector<LayerId> LayersPanel::selected() const {
  std::vector<LayerId> out;
  for (auto& r : layers::tree(doc_, true))
    if (sel_.count(r.id)) out.push_back(r.id);
  return out;
}

std::vector<LayerId> LayersPanel::targets(LayerId id) const { return sel_.count(id) ? selected() : std::vector<LayerId>{id}; }

void LayersPanel::startRename(LayerId id) {
  if (auto* l = doc_.layer(id)) {
    renaming_ = id;
    renameText_ = l->name;
    renameFocus_ = true;
  }
}

void LayersPanel::newLayer(bool sub, bool random) {
  run([&] {
    LayerId at = !selected().empty() ? selected().back() : doc_.state().currentLayer;
    auto* l = doc_.layer(at);
    LayerId parent = sub ? at : l ? l->parent : kNoLayer;
    Color c = random ? layers::randomColor(colourSeed_++) : newLayerColor;
    LayerId id = layers::create(doc_, parent, "", c, sub ? std::nullopt : std::optional<LayerId>(at));
    sel_ = {id};
    anchor_ = cursor_ = id;
    startRename(id);
    renameNew_ = true;
  });
}

std::vector<LayersPanel::Shown> LayersPanel::rows() const {
  const bool filtered = fOn_ || fOff_ || fLocked_ || fUnlocked_ || fObjects_ || fEmpty_ || fSelected_ || !search_.empty();
  std::vector<Shown> out;
  std::set<LayerId> used;
  if (fObjects_ || fEmpty_)
    for (auto& [id, o] : doc_.state().objects) used.insert(o->layer);
  for (auto& r : layers::tree(doc_, filtered || sorting_)) {
    if (filtered) {
      auto look = doc_.layerLook(r.id, {});
      const Layer& l = *doc_.layer(r.id);
      if (fOn_ && !look.visible) continue;
      if (fOff_ && look.visible) continue;
      if (fLocked_ && !look.locked) continue;
      if (fUnlocked_ && look.locked) continue;
      if (fObjects_ && !used.count(r.id)) continue;
      if (fEmpty_ && used.count(r.id)) continue;
      if (fSelected_ && !filterSel_.count(r.id)) continue;
      if (!search_.empty() && !layers::matches(l.name, search_)) continue;
    }
    out.push_back({r.id, r.depth, r.hasChildren});
  }
  if (sorting_) {
    const ViewContext view = doc_.view();
    auto hue = [](const Color& c) { return (int(c.r) << 16) | (int(c.g) << 8) | c.b; };
    auto less = [&](const Shown& x, const Shown& y) {
      const Layer &a = *doc_.layer(x.id), &b = *doc_.layer(y.id);
      auto la = doc_.layerLook(a.id, view), lb = doc_.layerLook(b.id, view);
      switch (sortColumn_) {
        case cCurrent: return (a.id == doc_.state().currentLayer) > (b.id == doc_.state().currentLayer);
        case cOn: return a.visible > b.visible;
        case cLock: return a.locked > b.locked;
        case cColor: return hue(a.color) < hue(b.color);
        case cMaterial: return layers::naturalLess(a.material, b.material);
        case cLinetype: return layers::naturalLess(a.linetype, b.linetype);
        case cPrintColor: return hue(a.printColor) < hue(b.printColor);
        case cPrintWidth: return a.printWidth < b.printWidth;
        case cSection: return a.section.has_value() > b.section.has_value();
        case cModelOn: return a.modelOn > b.modelOn;
        case cNewDetailOn: return a.newDetailOn > b.newDetailOn;
        case cViewOn: return la.visible > lb.visible;
        case cViewColor: return hue(la.color) < hue(lb.color);
        case cViewPrintColor: return hue(la.printColor) < hue(lb.printColor);
        case cViewPrintWidth: return la.printWidth < lb.printWidth;
        default: return layers::naturalLess(a.name, b.name);
      }
    };
    // Sorted among brothers and sisters, so the tree still reads as one.
    std::vector<Shown> tree;
    std::function<void(LayerId)> walk = [&](LayerId parent) {
      std::vector<Shown> kids;
      for (auto& r : out)
        if (doc_.layer(r.id)->parent == parent) kids.push_back(r);
      std::stable_sort(kids.begin(), kids.end(), [&](auto& x, auto& y) { return sortDown_ ? less(y, x) : less(x, y); });
      for (auto& k : kids) {
        tree.push_back(k);
        if (doc_.layer(k.id)->expanded || filtered) walk(k.id);
      }
    };
    if (filtered) std::stable_sort(out.begin(), out.end(), [&](auto& x, auto& y) { return sortDown_ ? less(y, x) : less(x, y); });
    else walk(kNoLayer), out = tree;
  }
  return out;
}

// ---- toolbar -------------------------------------------------------------------------------

void LayersPanel::filterMenu() {
  auto item = [&](const char* label, bool& v) {
    if (ImGui::MenuItem(label, nullptr, v)) {
      v = !v;
      if (&v == &fSelected_ && v) filterSel_ = sel_;
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      fOn_ = fOff_ = fLocked_ = fUnlocked_ = fObjects_ = fEmpty_ = fSelected_ = false;
      v = true;
      if (&v == &fSelected_) filterSel_ = sel_;
    }
  };
  if (ImGui::MenuItem("All layers", nullptr, !(fOn_ || fOff_ || fLocked_ || fUnlocked_ || fObjects_ || fEmpty_ || fSelected_)))
    fOn_ = fOff_ = fLocked_ = fUnlocked_ = fObjects_ = fEmpty_ = fSelected_ = false;
  ImGui::Separator();
  item("On layers", fOn_);
  item("Off layers", fOff_);
  item("Locked layers", fLocked_);
  item("Unlocked layers", fUnlocked_);
  item("Layers with objects", fObjects_);
  item("Empty layers", fEmpty_);
  item("Selected layers", fSelected_);
  ImGui::TextDisabled("Right-click for only that one");
}

void LayersPanel::toolsMenu() {
  const auto s = selected();
  const bool any = !s.empty(), objs = !doc_.selection().empty();
  if (ImGui::MenuItem("Layer state manager...")) openStates();
  ImGui::Separator();
  if (ImGui::MenuItem("Select all", "Ctrl+A"))
    for (auto& r : rows()) sel_.insert(r.id);
  if (ImGui::MenuItem("Select the layers of the selected objects", nullptr, false, objs)) {
    sel_.clear();
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id)) sel_.insert(o->layer);
  }
  if (ImGui::MenuItem("Invert selection")) {
    std::set<LayerId> n;
    for (auto& r : rows())
      if (!sel_.count(r.id)) n.insert(r.id);
    sel_ = n;
  }
  auto pickObjects = [&](bool sub) {
    std::vector<ObjectId> ids;
    for (auto id : layers::objectsOn(doc_, s, sub))
      if (auto o = doc_.get(id); o && doc_.isSelectable(*o)) ids.push_back(id);
    doc_.selectOnly(ids);
    print_(std::to_string(ids.size()) + " objects selected");
  };
  if (ImGui::MenuItem("Select objects", nullptr, false, any)) pickObjects(false);
  if (ImGui::MenuItem("Select sublayer objects", nullptr, false, any)) pickObjects(true);
  if (ImGui::MenuItem("Change object layer", nullptr, false, objs && s.size() == 1)) {
    std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
    run([&] { layers::changeObjectLayer(doc_, ids, s.front()); });
  }
  if (ImGui::MenuItem("Copy objects to layer", nullptr, false, objs && s.size() == 1)) {
    std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
    run([&] { layers::copyObjectsToLayer(doc_, ids, s.front()); });
  }
  ImGui::Separator();
  if (ImGui::MenuItem("All layers on")) layers::allOn(doc_);
  auto expandAll = [&](bool on) {
    std::vector<LayerId> all;
    for (auto& r : layers::tree(doc_, true))
      if (r.hasChildren) all.push_back(r.id);
    layers::edit(doc_, on ? "Expand layers" : "Collapse layers", all, [&](Layer& l) { l.expanded = on; });
  };
  if (ImGui::MenuItem("Expand all")) expandAll(true);
  if (ImGui::MenuItem("Collapse all")) expandAll(false);
  ImGui::MenuItem("Column sort", nullptr, &sorting_);
  ImGui::Separator();
  if (ImGui::MenuItem("Delete empty layers")) run([&] { print_("Deleted " + std::to_string(layers::purgeEmpty(doc_)) + " empty layers"); });
}

void LayersPanel::toolbar() {
  // Drawn buttons: the names show as tooltips.
  auto button = [&](const char* id, const char* tip, const std::function<void(ImDrawList*, ImVec2, float, ImU32)>& draw, bool enabled = true) {
    float h = ImGui::GetFrameHeight();
    ImGui::BeginDisabled(!enabled);
    ImVec2 a = ImGui::GetCursorScreenPos();
    int hit = ImGui::Button((std::string("##") + id).c_str(), {h, h}) ? 1 : 0;
    if (enabled && ImGui::IsItemClicked(ImGuiMouseButton_Right)) hit = 2;
    draw(ImGui::GetWindowDrawList(), {a.x + h / 2, a.y + h / 2}, h * 0.30f, ImGui::GetColorU32(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
    ImGui::EndDisabled();
    ImGui::SameLine(0, 3);
    return hit;
  };
  auto sheet = [](ImDrawList* d, ImVec2 c, float s, ImU32 k) { d->AddRect({c.x - s, c.y - s * 0.8f}, {c.x + s * 0.4f, c.y + s * 0.9f}, k, 1.f, 1.4f); };
  auto plus = [](ImDrawList* d, ImVec2 c, float s, ImU32) {
    ImU32 g = IM_COL32(120, 215, 120, 255);
    d->AddLine({c.x + s * 0.2f, c.y - s * 0.6f}, {c.x + s * 1.2f, c.y - s * 0.6f}, g, 2);
    d->AddLine({c.x + s * 0.7f, c.y - s * 1.1f}, {c.x + s * 0.7f, c.y - s * 0.1f}, g, 2);
  };
  auto arrow = [](float dy, bool out) {
    return [dy, out](ImDrawList* d, ImVec2 c, float s, ImU32 k) {
      if (out) {
        d->AddLine({c.x + s, c.y + s * 0.6f}, {c.x - s * 0.6f, c.y + s * 0.6f}, k, 1.8f);
        d->AddLine({c.x - s * 0.6f, c.y + s * 0.6f}, {c.x - s * 0.6f, c.y - s * 0.3f}, k, 1.8f);
        d->AddTriangleFilled({c.x - s * 0.6f, c.y - s}, {c.x - s * 1.2f, c.y - s * 0.2f}, {c.x, c.y - s * 0.2f}, k);
        return;
      }
      d->AddTriangleFilled({c.x, c.y + s * dy}, {c.x - s, c.y - s * 0.5f * dy}, {c.x + s, c.y - s * 0.5f * dy}, k);
    };
  };
  const auto s = selected();
  const bool any = !s.empty();
  if (int k = button("new", "New layer (Ins). Right-click: with a random colour", [&](auto* d, auto c, auto z, auto k) { sheet(d, c, z, k), plus(d, c, z, k); }))
    newLayer(false, k == 2);
  if (int k = button("sub", "New sublayer. Right-click: with a random colour", [&](auto* d, auto c, auto z, auto k) {
        d->AddLine({c.x - z * 1.2f, c.y - z}, {c.x - z * 1.2f, c.y + z * 0.4f}, k, 1.4f);
        d->AddLine({c.x - z * 1.2f, c.y + z * 0.4f}, {c.x - z * 0.7f, c.y + z * 0.4f}, k, 1.4f);
        sheet(d, {c.x + z * 0.3f, c.y + z * 0.3f}, z * 0.8f, k), plus(d, c, z, k);
      }))
    newLayer(true, k == 2);
  if (button("del", "Delete the selected layers", [](auto* d, auto c, auto z, auto) {
        ImU32 r = IM_COL32(235, 100, 90, 255);
        d->AddLine({c.x - z, c.y - z}, {c.x + z, c.y + z}, r, 2), d->AddLine({c.x - z, c.y + z}, {c.x + z, c.y - z}, r, 2);
      }, any)) {
    toDelete_ = s;
    confirmDelete_ = true;
  }
  if (button("up", "Move up", arrow(-1, false), any)) run([&] { layers::moveUp(doc_, s); });
  if (button("down", "Move down", arrow(1, false), any)) run([&] { layers::moveDown(doc_, s); });
  if (button("out", "Move up one parent", arrow(0, true), any)) run([&] { layers::moveUpOneParent(doc_, s); });
  const bool filtered = fOn_ || fOff_ || fLocked_ || fUnlocked_ || fObjects_ || fEmpty_ || fSelected_;
  if (filtered) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  if (button("filter", "Filter", [](auto* d, auto c, auto z, auto k) {
        ImVec2 p[4] = {{c.x - z, c.y - z * 0.8f}, {c.x + z, c.y - z * 0.8f}, {c.x + z * 0.2f, c.y + z * 0.1f}, {c.x - z * 0.2f, c.y + z * 0.1f}};
        d->AddConvexPolyFilled(p, 4, k);
        d->AddRectFilled({c.x - z * 0.2f, c.y}, {c.x + z * 0.2f, c.y + z}, k);
      }))
    ImGui::OpenPopup("layerfilter");
  if (filtered) ImGui::PopStyleColor();
  if (button("tools", "Tools", [](auto* d, auto c, auto z, auto k) {
        for (int i = -1; i <= 1; ++i) d->AddLine({c.x - z, c.y + i * z * 0.7f}, {c.x + z, c.y + i * z * 0.7f}, k, 1.8f);
      }))
    ImGui::OpenPopup("layertools");
  if (!floating_ && button("float", "Show the layers in a window of their own", [](auto* d, auto c, auto z, auto k) {
        d->AddRect({c.x - z, c.y - z * 0.3f}, {c.x + z * 0.4f, c.y + z}, k, 0.f, 1.4f);
        d->AddRectFilled({c.x - z * 0.3f, c.y - z}, {c.x + z, c.y + z * 0.2f}, k);
      }))
    floating_ = true;
  if (ImGui::BeginPopup("layerfilter")) {
    filterMenu();
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("layertools")) {
    toolsMenu();
    ImGui::EndPopup();
  }
  ImGui::NewLine();
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##search", "Search layers (* and ? work)", &search_);
  if (matching_) {
    ImGui::TextColored({1, 0.8f, 0.3f, 1}, "Click the layer to match");
    ImGui::SameLine();
    if (ImGui::SmallButton("Cancel")) matching_ = false;
  }
}

// ---- table ----------------------------------------------------------------------------------

void LayersPanel::nameCell(const Shown& r, const Layer& l, const std::vector<Shown>& rows) {
  const float step = 14 * ImGui::GetFontSize() / 15.f, h = ImGui::GetTextLineHeight() + 2;
  ImVec2 at = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const bool isSel = sel_.count(r.id) > 0;
  // The whole row can be clicked and dragged; cells after this one sit on top of it.
  ImGui::SetNextItemAllowOverlap();
  if (ImGui::Selectable("##row", isSel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, {0, h})) {
    ImGuiIO& io = ImGui::GetIO();
    const float arrowX = at.x + r.depth * step;
    if (matching_) {
      auto to = matchTo_;
      run([&] { layers::matchProperties(doc_, to, r.id); });
      matching_ = false;
    } else if (r.hasChildren && io.MousePos.x >= arrowX && io.MousePos.x < arrowX + step) {
      layers::edit(doc_, "Expand layer", {r.id}, [](Layer& x) { x.expanded = !x.expanded; });
    } else if (ImGui::IsMouseDoubleClicked(0)) {
      startRename(r.id);
      renameNew_ = false;
    } else if (io.KeyShift && anchor_ != kNoLayer) {
      auto idx = [&](LayerId id) {
        for (std::size_t i = 0; i < rows.size(); ++i)
          if (rows[i].id == id) return int(i);
        return -1;
      };
      int a = idx(anchor_), b = idx(r.id);
      if (!io.KeyCtrl) sel_.clear();
      if (a >= 0 && b >= 0)
        for (int i = std::min(a, b); i <= std::max(a, b); ++i) sel_.insert(rows[i].id);
    } else if (io.KeyCtrl) {
      if (!sel_.erase(r.id)) sel_.insert(r.id);
      anchor_ = r.id;
    } else {
      sel_ = {r.id};
      anchor_ = r.id;
    }
    cursor_ = r.id;
  }
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoDisableHover)) {
    if (!sel_.count(r.id)) sel_ = {r.id};
    LayerId id = r.id;
    ImGui::SetDragDropPayload("akriti-layer", &id, sizeof id);
    ImGui::Text("%s%s", l.name.c_str(), sel_.size() > 1 ? (" and " + std::to_string(sel_.size() - 1) + " more").c_str() : "");
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    float f = (ImGui::GetIO().MousePos.y - a.y) / std::max(1.f, b.y - a.y);
    int zone = f < 0.28f ? 0 : f > 0.72f ? 2 : 1;   // above, under it as a sublayer, below
    if (ImGui::AcceptDragDropPayload("akriti-layer", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
      ImU32 c = IM_COL32(255, 160, 60, 255);
      if (zone == 1) d->AddRect(a, b, c, 0.f, 2.f);
      else d->AddLine({a.x, zone ? b.y : a.y}, {b.x, zone ? b.y : a.y}, c, 2);
      if (ImGui::IsMouseReleased(0)) run([&] {
          if (zone == 1) return layers::move(doc_, selected(), r.id);
          std::optional<LayerId> before;
          if (zone == 0) before = r.id;
          else {
            bool next = false;
            for (auto& x : doc_.state().layers) {
              if (x.parent != l.parent) continue;
              if (next) {
                before = x.id;
                break;
              }
              next = x.id == r.id;
            }
          }
          layers::move(doc_, selected(), l.parent, before);
        });
    }
    ImGui::EndDragDropTarget();
  }
  float x = at.x + r.depth * step;
  ImU32 text = ImGui::GetColorU32(doc_.layerLook(r.id, {}).visible ? ImGuiCol_Text : ImGuiCol_TextDisabled);
  if (r.hasChildren) {
    ImVec2 c{x + step * 0.45f, at.y + h / 2};
    float s = step * 0.28f;
    if (l.expanded) d->AddTriangleFilled({c.x - s, c.y - s * 0.6f}, {c.x + s, c.y - s * 0.6f}, {c.x, c.y + s * 0.8f}, text);
    else d->AddTriangleFilled({c.x - s * 0.6f, c.y - s}, {c.x - s * 0.6f, c.y + s}, {c.x + s * 0.8f, c.y}, text);
  }
  x += step;
  if (renaming_ != r.id) {
    d->AddText({x, at.y + 1}, text, l.name.c_str());
    return;
  }
  // Renaming in place.
  ImGui::SetCursorScreenPos({x - 3, at.y - 1});
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {3, 1});
  ImGui::SetNextItemWidth(std::max(60.f, ImGui::GetColumnWidth() - (x - at.x)));
  if (renameFocus_) ImGui::SetKeyboardFocusHere();
  bool enter = ImGui::InputText("##rename", &renameText_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  bool active = ImGui::IsItemActive();
  bool another = active && renameNew_ && (ImGui::IsKeyPressed(ImGuiKey_Tab) || ImGui::IsKeyPressed(ImGuiKey_Insert));
  bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
  ImGui::PopStyleVar();
  if (renameFocus_) {
    renameFocus_ = false;
  } else if (enter || another || cancel || !active) {
    LayerId id = renaming_;
    std::string name = renameText_;
    renaming_ = kNoLayer;
    if (!cancel) run([&] { layers::rename(doc_, id, name); });
    if (another) {
      sel_ = {id};
      newLayer(false, false);
    }
  }
}

void LayersPanel::contextMenu(LayerId id, int column) {
  const auto t = targets(id);
  const ViewContext view = doc_.view();
  const bool objs = !doc_.selection().empty();
  // What the column under the mouse offers first.
  if (column == cColor && ImGui::MenuItem("Random colour"))
    run([&] { layers::edit(doc_, "Random colour", t, [&](Layer& l) { l.color = layers::randomColor(colourSeed_++); }); });
  if (column >= cColor && column <= cViewPrintWidth && ImGui::MenuItem("Restore default")) run([&] {
      if (column >= cViewOn)
        return layers::editOverride(doc_, view, t, [&](LayerOverride& o) {
          if (column == cViewOn) o.visible.reset();
          if (column == cViewColor) o.color.reset();
          if (column == cViewPrintColor) o.printColor.reset();
          if (column == cViewPrintWidth) o.printWidth.reset();
        });
      layers::edit(doc_, "Restore default", t, [&](Layer& l) {
        const Layer def;
        switch (column) {
          case cColor: l.color = Color{0, 0, 0}; break;
          case cMaterial: l.material.clear(); break;
          case cLinetype: l.linetype = def.linetype; break;
          case cPrintColor: l.printColor = def.printColor; break;
          case cPrintWidth: l.printWidth = 0; break;
          case cSection: l.section.reset(); break;
          case cModelOn: l.modelOn = true; break;
          case cNewDetailOn: l.newDetailOn = true; break;
          default: break;
        }
      });
    });
  if (view.layout) {
    // Layer visibility across details, as Rhino's Layout On and Detail On columns offer it.
    std::vector<ViewContext> here, everywhere;
    for (auto& [oid, o] : doc_.state().objects)
      if (o->detail) {
        everywhere.push_back({o->space, oid});
        if (o->space == view.layout) here.push_back({o->space, oid});
      }
    auto set = [&](const std::vector<ViewContext>& in, const std::function<bool(const ViewContext&)>& on) {
      run([&] {
        Transaction tx(doc_, "Layer in details");
        for (auto& v : in) {
          bool s = on(v);
          layers::editOverride(doc_, v, t, [&](LayerOverride& o) { o.visible = s; });
        }
      });
    };
    if (view.detail) {
      if (ImGui::BeginMenu("Layer on in this detail only")) {
        if (ImGui::MenuItem("This layout")) set(here, [&](auto& v) { return v.detail == view.detail; });
        if (ImGui::MenuItem("All layouts")) set(everywhere, [&](auto& v) { return v.detail == view.detail; });
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu("Layer off in this detail only")) {
        if (ImGui::MenuItem("This layout")) set(here, [&](auto& v) { return v.detail != view.detail; });
        if (ImGui::MenuItem("All layouts")) set(everywhere, [&](auto& v) { return v.detail != view.detail; });
        ImGui::EndMenu();
      }
    } else {
      std::set<ObjectId> picked;
      for (auto oid : doc_.selection())
        if (auto o = doc_.get(oid); o && o->detail) picked.insert(oid);
      ImGui::BeginDisabled(picked.empty());
      if (ImGui::BeginMenu("Layer on in selected details only")) {
        if (ImGui::MenuItem("This layout")) set(here, [&](auto& v) { return picked.count(v.detail) > 0; });
        if (ImGui::MenuItem("All layouts")) set(everywhere, [&](auto& v) { return picked.count(v.detail) > 0; });
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu("Layer off in selected details only")) {
        if (ImGui::MenuItem("This layout")) set(here, [&](auto& v) { return !picked.count(v.detail); });
        if (ImGui::MenuItem("All layouts")) set(everywhere, [&](auto& v) { return !picked.count(v.detail); });
        ImGui::EndMenu();
      }
      ImGui::EndDisabled();
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem("Set current")) run([&] {
      if (!doc_.layerLook(id, {}).visible) throw std::runtime_error("turn the layer on before making it current");
      doc_.setCurrentLayer(id);
    });
  if (ImGui::MenuItem("One layer on")) layers::oneLayerOn(doc_, id);
  ImGui::Separator();
  auto pickObjects = [&](bool sub) {
    std::vector<ObjectId> ids;
    for (auto oid : layers::objectsOn(doc_, t, sub))
      if (auto o = doc_.get(oid); o && doc_.isSelectable(*o)) ids.push_back(oid);
    doc_.selectOnly(ids);
    print_(std::to_string(ids.size()) + " objects selected");
  };
  if (ImGui::MenuItem("Select objects")) pickObjects(false);
  if (ImGui::MenuItem("Select sublayer objects")) pickObjects(true);
  std::vector<ObjectId> objects(doc_.selection().begin(), doc_.selection().end());
  if (ImGui::MenuItem("Change object layer", nullptr, false, objs)) run([&] { layers::changeObjectLayer(doc_, objects, id); });
  if (ImGui::MenuItem("Copy objects to layer", nullptr, false, objs)) run([&] { layers::copyObjectsToLayer(doc_, objects, id); });
  ImGui::Separator();
  if (ImGui::MenuItem("New layer", "Ins")) sel_ = {id}, newLayer(false, false);
  if (ImGui::MenuItem("New sublayer")) sel_ = {id}, newLayer(true, false);
  if (ImGui::MenuItem("Duplicate layer")) run([&] { layers::duplicate(doc_, t, false); });
  if (ImGui::MenuItem("Duplicate layer and objects")) run([&] { layers::duplicate(doc_, t, true); });
  if (ImGui::MenuItem("Match properties")) matching_ = true, matchTo_ = t;
  ImGui::Separator();
  if (ImGui::MenuItem("Rename", "F2")) startRename(id), renameNew_ = false;
  if (ImGui::MenuItem("Delete")) toDelete_ = t, confirmDelete_ = true;
  auto expand = [&](bool on) { layers::edit(doc_, "Expand layers", t, [&](Layer& l) { l.expanded = on; }); };
  if (ImGui::MenuItem("Expand sublayers")) expand(true);
  if (ImGui::MenuItem("Collapse sublayers")) expand(false);
}

void LayersPanel::table(const std::vector<Shown>& rows) {
  const ViewContext view = doc_.view();
  const float em = ImGui::GetFontSize();
  const char* where = view.detail ? "Detail" : "Layout";
  ImGuiTableFlags fl = ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable |
                       ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
  if (sorting_) fl |= ImGuiTableFlags_Sortable;
  float below = doc_.selection().empty() ? 0 : ImGui::GetFrameHeightWithSpacing();
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {3, 1});
  if (!ImGui::BeginTable("layers", cCount, fl, {0, -below - 2})) {
    ImGui::PopStyleVar();
    return;
  }
  auto col = [&](const char* name, float w, bool shown = true) {
    ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthFixed | (shown ? 0 : ImGuiTableColumnFlags_DefaultHide), w * em);
  };
  ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHide | ImGuiTableColumnFlags_NoReorder, 8 * em);
  col("Current", 3.3f);
  col("On", 1.6f);
  col("Lock", 2.2f);
  col("Color", 2.4f);
  col("Material", 5.5f);
  col("Linetype", 5.5f);
  col("Print color", 4.6f);
  col("Print width", 4.8f);
  col("Section style", 5.6f);
  col("Model on", 4.0f, false);
  col("New detail on", 5.8f, false);
  std::string names[4] = {std::string(where) + " on", std::string(where) + " color", std::string(where) + " print color", std::string(where) + " print width"};
  const float widths[4] = {4.2f, 5.0f, 7.0f, 7.0f};
  for (int i = 0; i < 4; ++i)
    ImGui::TableSetupColumn((names[i] + "###view" + std::to_string(i)).c_str(), ImGuiTableColumnFlags_WidthFixed, widths[i] * em);
  for (int i = 0; i < 4; ++i) ImGui::TableSetColumnEnabled(cViewOn + i, view.layout != 0);
  ImGui::TableSetupScrollFreeze(1, 1);
  ImGui::TableHeadersRow();
  if (sorting_)
    if (auto* sp = ImGui::TableGetSortSpecs(); sp && sp->SpecsCount) {
      sortColumn_ = sp->Specs[0].ColumnIndex;
      sortDown_ = sp->Specs[0].SortDirection == ImGuiSortDirection_Descending;
    }
  const float line = ImGui::GetTextLineHeight();
  int menuColumn = -1;
  for (auto& r : rows) {
    const Layer* lp = doc_.layer(r.id);
    if (!lp) continue;   // an earlier row's click changed the table
    const Layer l = *lp;
    ImGui::PushID(int(l.id));
    ImGui::TableNextRow(0, line + 4);
    const bool current = doc_.state().currentLayer == l.id;
    if (current) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(214, 128, 46, 50));
    ImGui::TableSetColumnIndex(cName);
    nameCell(r, l, rows);
    bool rowMenu = ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
                   ImGui::IsMouseHoveringRect({ImGui::GetWindowPos().x, ImGui::GetCurrentTable()->RowPosY1},
                                              {ImGui::GetWindowPos().x + 10000, ImGui::GetCurrentTable()->RowPosY2}) &&
                   ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const auto look = doc_.layerLook(l.id, {});
    const auto here = doc_.layerLook(l.id, view);
    auto cell = [&](int c) { return ImGui::TableSetColumnIndex(c); };
    auto colorPopup = [&](const char* id, Color now, const std::function<void(const Color&)>& set) {
      if (ImGui::BeginPopup(id)) {
        if (pickColor("c", now)) run([&] { set(now); });
        ImGui::EndPopup();
      }
    };
    auto edit = [&](const char* label, const std::function<void(Layer&)>& f) { run([&] { layers::edit(doc_, label, targets(l.id), f); }); };
    auto over = [&](const std::function<void(LayerOverride&)>& f) { run([&] { layers::editOverride(doc_, view, targets(l.id), f); }); };
    if (cell(cCurrent)) {
      auto k = icon("cur");
      check(k, current);
      if (k.clicked && !current) run([&] {
          if (!look.visible) throw std::runtime_error("turn the layer on before making it current");
          doc_.setCurrentLayer(l.id);
        });
    }
    if (cell(cOn)) {
      auto k = icon("on");
      bulb(k.c, k.b.y - k.a.y, !l.visible ? 0 : look.visible || !l.modelOn ? 1 : 2);
      if (k.clicked) run([&] { layers::setVisible(doc_, targets(l.id), !l.visible); });
    }
    if (cell(cLock)) {
      auto k = icon("lock");
      padlock(k.c, k.b.y - k.a.y, l.locked ? 1 : look.locked ? 2 : 0);
      if (k.clicked) run([&] { layers::setLocked(doc_, targets(l.id), !l.locked); });
    }
    if (cell(cColor)) {
      auto k = icon("color");
      swatch(k, l.color);
      if (k.clicked) ImGui::OpenPopup("colorp");
      colorPopup("colorp", l.color, [&](const Color& c) { layers::edit(doc_, "Layer colour", targets(l.id), [&](Layer& x) { x.color = c; }); });
    }
    if (cell(cMaterial)) {
      MaterialPtr m = l.material.empty() ? nullptr : documentMaterial(doc_, l.material);
      auto k = icon("mat");
      ImDrawList* d = ImGui::GetWindowDrawList();
      ImVec2 c{k.a.x + line * 0.5f, k.c.y};
      if (m) d->AddCircleFilled(c, line * 0.36f, u32(m->base), 16);
      d->AddCircle(c, line * 0.36f, IM_COL32(200, 200, 200, 120), 16);
      ImGui::PushClipRect(k.a, k.b, true);
      if (m) d->AddText({k.a.x + line * 1.1f, k.a.y + 1}, ImGui::GetColorU32(ImGuiCol_Text), m->name.c_str());
      ImGui::PopClipRect();
      if (k.clicked) ImGui::OpenPopup("matp");
      ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, ImGui::GetFontSize() * 24});
      if (ImGui::BeginPopup("matp")) {
        std::string id = m ? m->id : "";
        if (materialList(doc_, id, "None")) {
          edit("Layer material", [&](Layer& x) { x.material = id; });
          ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
      }
    }
    if (cell(cLinetype)) {
      auto k = icon("lt");
      ImGui::PushClipRect(k.a, k.b, true);
      ImGui::GetWindowDrawList()->AddText({k.a.x + 2, k.a.y + 1}, ImGui::GetColorU32(ImGuiCol_Text), l.linetype.c_str());
      ImGui::PopClipRect();
      if (k.clicked) ImGui::OpenPopup("ltp");
      if (ImGui::BeginPopup("ltp")) {
        std::string pick;
        if (linetypeList(doc_, l.linetype, pick)) edit("Layer linetype", [&](Layer& x) { x.linetype = pick; });
        ImGui::EndPopup();
      }
    }
    if (cell(cPrintColor)) {
      auto k = icon("pc");
      diamond(k, l.printColor);
      if (k.clicked) ImGui::OpenPopup("pcp");
      colorPopup("pcp", l.printColor, [&](const Color& c) { layers::edit(doc_, "Layer print colour", targets(l.id), [&](Layer& x) { x.printColor = c; }); });
    }
    auto widthCell = [&](const char* id, double w, const std::function<void(double)>& set) {
      auto k = icon(id);
      ImGui::GetWindowDrawList()->AddText({k.a.x + 2, k.a.y + 1}, ImGui::GetColorU32(ImGuiCol_Text), printWidthText(w).c_str());
      std::string p = std::string(id) + "p";
      if (k.clicked) ImGui::OpenPopup(p.c_str());
      if (ImGui::BeginPopup(p.c_str())) {
        double pick = w;
        if (printWidthList(w, pick)) run([&] { set(pick); });
        ImGui::EndPopup();
      }
    };
    if (cell(cPrintWidth))
      widthCell("pw", l.printWidth, [&](double w) { layers::edit(doc_, "Layer print width", targets(l.id), [&](Layer& x) { x.printWidth = w; }); });
    if (cell(cSection)) {
      auto k = icon("sec");
      std::string t = !l.section ? "None" : l.section->hatch.empty() ? "Custom" : l.section->hatch;
      ImGui::GetWindowDrawList()->AddText({k.a.x + 2, k.a.y + 1}, ImGui::GetColorU32(l.section ? ImGuiCol_Text : ImGuiCol_TextDisabled), t.c_str());
      if (k.clicked) ImGui::OpenPopup("secp");
      if (ImGui::BeginPopup("secp")) {
        SectionStyle s = l.section.value_or(SectionStyle{});
        ImGui::Text("Section style of %s", l.name.c_str());
        ImGui::Separator();
        if (ImGui::Button("None")) {
          edit("Section style", [](Layer& x) { x.section.reset(); });
          ImGui::CloseCurrentPopup();
        } else if (sectionEditor(s)) {
          edit("Section style", [&](Layer& x) { x.section = s; });
        }
        ImGui::EndPopup();
      }
    }
    if (cell(cModelOn)) {
      auto k = icon("mon");
      bulb(k.c, k.b.y - k.a.y, l.modelOn);
      if (k.clicked) edit("Model on", [on = !l.modelOn](Layer& x) { x.modelOn = on; });
    }
    if (cell(cNewDetailOn)) {
      auto k = icon("nd");
      bulb(k.c, k.b.y - k.a.y, l.newDetailOn);
      if (k.clicked) edit("New detail on", [on = !l.newDetailOn](Layer& x) { x.newDetailOn = on; });
    }
    if (view.layout) {
      auto* o = layers::overrideOf(doc_, view, l.id);
      const bool vis = !o || o->visible.value_or(true);
      // A setting of this view's own is marked with a small dot.
      auto own = [&](const Icon& k, bool set) {
        if (set) ImGui::GetWindowDrawList()->AddCircleFilled({k.b.x - 4, k.a.y + 4}, 2.2f, IM_COL32(255, 160, 60, 255));
      };
      const bool ownColor = o && o->color, ownPrint = o && o->printColor;
      if (cell(cViewOn)) {
        auto k = icon("von");
        bulb(k.c, k.b.y - k.a.y, !vis ? 0 : here.visible ? 1 : 2);
        if (k.clicked) over([on = !vis](LayerOverride& x) { x.visible = on; });
      }
      if (cell(cViewColor)) {
        auto k = icon("vc");
        swatch(k, here.color);
        own(k, ownColor);
        if (k.clicked) ImGui::OpenPopup("vcp");
        colorPopup("vcp", here.color, [&](const Color& c) { over([&](LayerOverride& x) { x.color = c; }); });
      }
      if (cell(cViewPrintColor)) {
        auto k = icon("vpc");
        diamond(k, here.printColor);
        own(k, ownPrint);
        if (k.clicked) ImGui::OpenPopup("vpcp");
        colorPopup("vpcp", here.printColor, [&](const Color& c) { over([&](LayerOverride& x) { x.printColor = c; }); });
      }
      if (cell(cViewPrintWidth)) widthCell("vpw", here.printWidth, [&](double w) { over([&](LayerOverride& x) { x.printWidth = w; }); });
    }
    if (rowMenu) {
      menuColumn = ImGui::TableGetHoveredColumn();
      if (!sel_.count(l.id)) sel_ = {l.id}, anchor_ = cursor_ = l.id;
      ImGui::GetStateStorage()->SetInt(ImGui::GetID("menucol"), menuColumn);
      ImGui::OpenPopup("rowmenu");
    }
    if (ImGui::BeginPopup("rowmenu")) {
      contextMenu(l.id, ImGui::GetStateStorage()->GetInt(ImGui::GetID("menucol"), 0));
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  // A click on the empty space below the list lets go of the selection.
  if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemHovered() &&
      ImGui::GetIO().MousePos.y > ImGui::GetCursorScreenPos().y)
    sel_.clear();
  ImGui::EndTable();
  ImGui::PopStyleVar();
}

bool LayersPanel::inFront() const {
  if (!front_ || ImGui::GetFrameCount() - drawnAt_ > 1) return false;
  if (renaming_ != kNoLayer || ImGui::GetIO().KeyCtrl) return true;
  for (ImWchar c : ImGui::GetIO().InputQueueCharacters)
    if (c > 32 && c != '+' && c != '-') return false;
  return true;
}

bool LayersPanel::takesKeys() const {
  if (!inFront()) return false;
  if (renaming_ != kNoLayer) return true;
  for (auto k : {ImGuiKey_F2, ImGuiKey_Insert, ImGuiKey_Delete, ImGuiKey_DownArrow, ImGuiKey_UpArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow,
                 ImGuiKey_PageDown, ImGuiKey_PageUp, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_KeypadAdd, ImGuiKey_KeypadSubtract})
    if (ImGui::IsKeyPressed(k)) return true;
  return ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A);
}

void LayersPanel::keys(const std::vector<Shown>& rows) {
  front_ = front_ && ImGui::GetFrameCount() - drawnAt_ <= 1 && inFront();
  drawnAt_ = ImGui::GetFrameCount();
  if (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))
    // (This panel and its list only: the root is the whole side, and a click in Properties below is not one here.)
    front_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (renaming_ != kNoLayer || ImGui::GetIO().WantTextInput || rows.empty()) return;
  if (!front_ || ImGui::GetCurrentContext()->OpenPopupStack.Size) return;
  ImGuiIO& io = ImGui::GetIO();
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
  int at = 0;
  for (std::size_t i = 0; i < rows.size(); ++i)
    if (rows[i].id == cursor_) at = int(i);
  int to = at;
  if (pressed(ImGuiKey_DownArrow)) to = at + 1;
  if (pressed(ImGuiKey_UpArrow)) to = at - 1;
  if (pressed(ImGuiKey_PageDown)) to = at + 10;
  if (pressed(ImGuiKey_PageUp)) to = at - 10;
  if (pressed(ImGuiKey_Home)) to = 0;
  if (pressed(ImGuiKey_End)) to = int(rows.size()) - 1;
  to = std::clamp(to, 0, int(rows.size()) - 1);
  if (to != at) {
    cursor_ = rows[to].id;
    if (io.KeyShift && anchor_ != kNoLayer) {
      int a = at;
      for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].id == anchor_) a = int(i);
      sel_.clear();
      for (int i = std::min(a, to); i <= std::max(a, to); ++i) sel_.insert(rows[i].id);
    } else if (!io.KeyCtrl) {
      sel_ = {cursor_};
      anchor_ = cursor_;
    }
  }
  const bool any = !sel_.empty();
  if (pressed(ImGuiKey_F2) && any) startRename(selected().front()), renameNew_ = false;
  if (pressed(ImGuiKey_Insert)) newLayer(false, false);
  if (pressed(ImGuiKey_Delete) && any) toDelete_ = selected(), confirmDelete_ = true;
  if (io.KeyCtrl && pressed(ImGuiKey_A))
    for (auto& r : rows) sel_.insert(r.id);
  auto expand = [&](bool on) {
    std::vector<LayerId> ids = selected();
    if (io.KeyCtrl || io.KeyShift)
      for (auto id : selected())
        for (auto c : doc_.sublayers(id, true)) ids.push_back(c);
    layers::edit(doc_, "Expand layers", ids, [&](Layer& l) { l.expanded = on; });
  };
  if (any && (pressed(ImGuiKey_KeypadAdd) || pressed(ImGuiKey_RightArrow) || (pressed(ImGuiKey_Equal) && io.KeyShift))) expand(true);
  if (any && (pressed(ImGuiKey_KeypadSubtract) || pressed(ImGuiKey_LeftArrow) || pressed(ImGuiKey_Minus))) expand(false);
}

void LayersPanel::draw() {
  // Layers can go by undo, by a command or by another panel.
  std::erase_if(sel_, [&](LayerId id) { return !doc_.layer(id); });
  if (renaming_ != kNoLayer && !doc_.layer(renaming_)) renaming_ = kNoLayer;
  toolbar();
  auto r = rows();
  table(r);
  keys(r);
  if (!doc_.selection().empty() && ImGui::Button("Move selected objects to the current layer", {-1, 0})) {
    std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
    run([&] { layers::changeObjectLayer(doc_, ids, doc_.state().currentLayer); });
  }
  if (confirmDelete_) {
    confirmDelete_ = false;
    auto objects = layers::objectsOn(doc_, toDelete_, true);
    if (objects.empty()) run([&] { layers::remove(doc_, toDelete_); });
    else ImGui::OpenPopup("Delete layers?");
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::BeginPopupModal("Delete layers?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    std::size_t n = layers::objectsOn(doc_, toDelete_, true).size();
    ImGui::Text("%zu object%s on %s will be deleted too.", n, n == 1 ? "" : "s", toDelete_.size() == 1 ? "this layer" : "these layers");
    ImGui::TextDisabled("Undo brings everything back.");
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !ImGui::IsWindowAppearing()) || ImGui::Button("Delete", {110, 0})) {
      run([&] { layers::remove(doc_, toDelete_); });
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void LayersPanel::windows() {
  const float s = ImGui::GetFontSize() / 15.f;
  if (floating_) {
    ImGui::SetNextWindowSize({820 * s, 420 * s}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({180 * s, 120 * s}, ImGuiCond_FirstUseEver);
    if (std::exchange(windowFront_, false)) ImGui::SetNextWindowFocus();
    if (ImGui::Begin("Layers", &floating_, ImGuiWindowFlags_NoCollapse)) draw();
    ImGui::End();
  }
  if (statesOpen_) stateManager();
}

// ---- layer states ------------------------------------------------------------------------------

void LayersPanel::stateManager() {
  const float s = ImGui::GetFontSize() / 15.f;
  static layers::Restore w;
  static std::string search;
  ImGui::SetNextWindowSize({460 * s, 400 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({260 * s, 160 * s}, ImGuiCond_FirstUseEver);
  if (std::exchange(statesFront_, false)) ImGui::SetNextWindowFocus();
  if (ImGui::Begin("Layer state manager", &statesOpen_, ImGuiWindowFlags_NoCollapse)) {
    const ViewContext view = doc_.view();
    ImGui::SetNextItemWidth(-170 * s);
    bool enter = ImGui::InputTextWithHint("##name", "Name for the layers as they are now", &stateName_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Save") || enter) && !stateName_.empty()) run([&] {
        for (auto& x : doc_.state().layerStates)
          if (x.name == stateName_) throw std::runtime_error("there is already a state called " + stateName_ + "; use Update to change it");
        layers::saveState(doc_, stateName_, view);
        stateSel_ = stateName_;
        stateName_.clear();
      });
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Search states", &search);
    ImGui::BeginChild("list", {0, -150 * s}, ImGuiChildFlags_Borders);
    if (doc_.state().layerStates.empty()) ImGui::TextDisabled("No states saved yet.");
    auto states = doc_.state().layerStates;
    auto restore = [&](const std::string& n) {
      run([&] { print_("Restored " + std::to_string(layers::restoreState(doc_, n, w, view)) + " layers from " + n); });
    };
    for (auto& x : states) {
      if (!layers::matches(x.name, search)) continue;
      ImGui::PushID(x.name.c_str());
      if (ImGui::Selectable(x.name.c_str(), stateSel_ == x.name, ImGuiSelectableFlags_AllowDoubleClick)) {
        stateSel_ = x.name;
        if (ImGui::IsMouseDoubleClicked(0)) restore(x.name);
      }
      if (ImGui::BeginPopupContextItem("st")) {
        stateSel_ = x.name;
        static std::string to;
        if (ImGui::IsWindowAppearing()) to = x.name;
        if (ImGui::MenuItem("Restore")) restore(x.name);
        if (ImGui::MenuItem("Update to the layers as they are now")) run([&] { layers::saveState(doc_, x.name, view); });
        if (ImGui::MenuItem("Delete")) layers::deleteState(doc_, x.name);
        ImGui::Separator();
        ImGui::SetNextItemWidth(160 * s);
        if (ImGui::InputText("Rename", &to, ImGuiInputTextFlags_EnterReturnsTrue)) {
          run([&] { layers::renameState(doc_, x.name, to); });
          stateSel_ = to;
          ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::TextUnformatted("Restore:");
    if (ImGui::BeginTable("what", 4)) {
      auto box = [&](const char* n, bool& v) { ImGui::TableNextColumn(), ImGui::Checkbox(n, &v); };
      box("Current", w.current), box("On", w.visible), box("Lock", w.locked), box("Color", w.color);
      box("Material", w.material), box("Expanded", w.expanded), box("Linetype", w.linetype), box("Print color", w.printColor);
      box("Print width", w.printWidth), box("Section", w.section), box("New detail", w.newDetailOn);
      ImGui::EndTable();
    }
    if (view.layout) ImGui::TextDisabled("Restores into this %s only.", view.detail ? "detail" : "layout");
    ImGui::BeginDisabled(stateSel_.empty());
    if (ImGui::Button("Restore")) restore(stateSel_);
    ImGui::SameLine();
    if (ImGui::Button("Delete")) layers::deleteState(doc_, stateSel_), stateSel_.clear();
    ImGui::EndDisabled();
  }
  ImGui::End();
}

// ---- section style -------------------------------------------------------------------------------

bool LayersPanel::sectionEditor(SectionStyle& s) {
  bool ch = false;
  const float w = 150 * ImGui::GetFontSize() / 15.f;
  auto optionalColor = [&](const char* label, std::optional<Color>& c) {
    ImGui::PushID(label);
    bool own = c.has_value();
    if (ImGui::Checkbox("Own colour", &own)) {
      if (own) c = Color{0, 0, 0};
      else c.reset();
      ch = true;
    }
    if (c) {
      ImGui::SameLine();
      float f[3] = {c->r / 255.f, c->g / 255.f, c->b / 255.f};
      if (ImGui::ColorEdit3("##c", f, ImGuiColorEditFlags_NoInputs)) {
        c = Color{std::uint8_t(f[0] * 255), std::uint8_t(f[1] * 255), std::uint8_t(f[2] * 255), 255};
        ch = true;
      }
    } else {
      ImGui::SameLine();
      ImGui::TextDisabled("by object");
    }
    ImGui::PopID();
  };
  ImGui::SeparatorText("Hatch");
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo("Pattern", s.hatch.empty() ? "None" : s.hatch.c_str())) {
    if (ImGui::Selectable("None", s.hatch.empty())) s.hatch.clear(), ch = true;
    for (auto& h : standardHatches())
      if (ImGui::Selectable(h.name.c_str(), h.name == s.hatch)) s.hatch = h.name, ch = true;
    for (auto& h : doc_.state().hatches)
      if (ImGui::Selectable(h.name.c_str(), h.name == s.hatch)) s.hatch = h.name, ch = true;
    ImGui::EndCombo();
  }
  if (!s.hatch.empty()) {
    optionalColor("hatch", s.hatchColor);
    // Numbers apply when the edit ends, so undo has one step for each.
    float ang = float(s.hatchAngle), sc = float(s.hatchScale);
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputFloat("Rotation", &ang, 15, 45, "%.1f")) s.hatchAngle = ang, ch = true;
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputFloat("Scale", &sc, 0.25f, 1, "%.2f") && sc > 0.001f) s.hatchScale = sc, ch = true;
  }
  const char* back[] = {"None", "Viewport", "Colour"};
  int b = int(s.background);
  ImGui::SetNextItemWidth(w);
  if (ImGui::Combo("Background", &b, back, 3)) s.background = SectionStyle::Background(b), ch = true;
  if (s.background == SectionStyle::Background::Color) optionalColor("back", s.backgroundColor);
  ImGui::SeparatorText("Boundary");
  ch |= ImGui::Checkbox("Show", &s.boundary);
  if (s.boundary) {
    float bw = float(s.boundaryWidthScale);
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputFloat("Width scale", &bw, 0.5f, 1, "%.2f") && bw > 0) s.boundaryWidthScale = bw, ch = true;
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Linetype", s.boundaryLinetype.empty() ? "By layer" : s.boundaryLinetype.c_str())) {
      if (ImGui::Selectable("By layer", s.boundaryLinetype.empty())) s.boundaryLinetype.clear(), ch = true;
      std::string pick;
      if (linetypeList(doc_, s.boundaryLinetype, pick)) s.boundaryLinetype = pick, ch = true;
      ImGui::EndCombo();
    }
    optionalColor("boundary", s.boundaryColor);
  }
  ch |= ImGui::Checkbox("Section open objects", &s.fillOpen);
  return ch;
}

// ---- the selection's own settings ------------------------------------------------------------------

void LayersPanel::objectProperties() {
  std::vector<ObjectPtr> objs;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id)) objs.push_back(o);
  if (objs.empty()) return;
  const Object& first = *objs.front();
  const PlotAttributes p = first.plot;
  bool sameLt = true, sameScale = true, sameColor = true, sameWidth = true;
  for (auto& o : objs) {
    sameLt &= o->plot.linetype == p.linetype;
    sameScale &= o->plot.linetypeScale == p.linetypeScale;
    sameColor &= o->plot.printColor == p.printColor && o->plot.printColorByDisplay == p.printColorByDisplay;
    sameWidth &= o->plot.printWidth == p.printWidth;
  }
  auto set = [&](const char* label, const std::function<void(PlotAttributes&)>& f) {
    Transaction tx(doc_, label);
    for (auto& o : objs) {
      Object n = *o;
      f(n.plot);
      if (n.plot != o->plot) doc_.replace(n.id, n);
    }
  };
  props::row("Linetype");
  if (ImGui::BeginCombo("##linetype", !sameLt ? "Varies" : p.linetype.empty() ? "By layer" : p.linetype.c_str())) {
    if (ImGui::Selectable("By layer", sameLt && p.linetype.empty())) set("Linetype", [](PlotAttributes& a) { a.linetype.clear(); });
    std::string pick;
    if (linetypeList(doc_, sameLt ? p.linetype : "", pick)) set("Linetype", [&](PlotAttributes& a) { a.linetype = pick; });
    ImGui::EndCombo();
  }
  float sc = float(p.linetypeScale);
  props::row("Linetype scale");
  if (ImGui::InputFloat("##ltscale", &sc, 0, 0, sameScale ? "%.3g" : "varies", ImGuiInputTextFlags_EnterReturnsTrue) && sc > 0)
    set("Linetype scale", [&](PlotAttributes& a) { a.linetypeScale = sc; });
  props::row("Print colour");
  if (ImGui::BeginCombo("##printcolour", !sameColor ? "Varies" : p.printColorByDisplay ? "By display" : p.printColor ? "Custom" : "By layer")) {
    if (ImGui::Selectable("By display")) set("Print colour", [](PlotAttributes& a) { a.printColorByDisplay = true, a.printColor.reset(); });
    if (ImGui::Selectable("By layer")) set("Print colour", [](PlotAttributes& a) { a.printColorByDisplay = false, a.printColor.reset(); });
    Color c = p.printColor.value_or(Color{0, 0, 0});
    if (pickColor("pc", c)) set("Print colour", [&](PlotAttributes& a) { a.printColorByDisplay = false, a.printColor = c; });
    ImGui::EndCombo();
  }
  props::row("Print width");
  if (ImGui::BeginCombo("##printwidth", !sameWidth ? "Varies" : p.printWidth ? printWidthText(*p.printWidth).c_str() : "By layer")) {
    if (ImGui::Selectable("By layer")) set("Print width", [](PlotAttributes& a) { a.printWidth.reset(); });
    double pick = 0;
    if (printWidthList(p.printWidth.value_or(-99), pick)) set("Print width", [&](PlotAttributes& a) { a.printWidth = pick; });
    ImGui::EndCombo();
  }
}

// How it is filled and outlined where a clipping plane cuts it.
void LayersPanel::sectionProperties() {
  std::vector<ObjectPtr> objs;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id)) objs.push_back(o);
  if (objs.empty()) return;
  const PlotAttributes p = objs.front()->plot;
  bool sameSection = true;
  for (auto& o : objs) sameSection &= o->plot.section == p.section && o->plot.sectionByPlane == p.sectionByPlane;
  auto set = [&](const char* label, const std::function<void(PlotAttributes&)>& f) {
    Transaction tx(doc_, label);
    for (auto& o : objs) {
      Object n = *o;
      f(n.plot);
      if (n.plot != o->plot) doc_.replace(n.id, n);
    }
  };
  props::row("Section style");
  if (ImGui::BeginCombo("##section", !sameSection ? "Varies" : p.sectionByPlane ? "By clipping plane" : p.section ? "Custom" : "By layer")) {
    if (ImGui::Selectable("By layer")) set("Section style", [](PlotAttributes& a) { a.section.reset(), a.sectionByPlane = false; });
    if (ImGui::Selectable("By clipping plane")) set("Section style", [](PlotAttributes& a) { a.section.reset(), a.sectionByPlane = true; });
    if (ImGui::Selectable("Custom"))
      set("Section style", [&](PlotAttributes& a) { a.sectionByPlane = false, a.section = p.section.value_or(SectionStyle{}); });
    ImGui::EndCombo();
  }
  if (sameSection && p.section && !p.sectionByPlane) {
    SectionStyle st = *p.section;
    props::row("Its settings");
    if (ImGui::Button("Change...")) ImGui::OpenPopup("sectionstyle");
    if (ImGui::BeginPopup("sectionstyle")) {
      if (sectionEditor(st)) set("Section style", [&](PlotAttributes& a) { a.section = st; });
      ImGui::EndPopup();
    }
  }
}

// ---- status bar ------------------------------------------------------------------------------------

void LayersPanel::statusPane() {
  auto* cur = doc_.layer(doc_.state().currentLayer);
  if (!cur) return;
  ImVec2 a = ImGui::GetCursorScreenPos();
  float h = ImGui::GetTextLineHeight();
  ImGui::Dummy({h, h});
  ImGui::GetWindowDrawList()->AddRectFilled({a.x + 2, a.y + 3}, {a.x + h - 2, a.y + h - 1}, u32(cur->color), 2);
  ImGui::GetWindowDrawList()->AddRect({a.x + 2, a.y + 3}, {a.x + h - 2, a.y + h - 1}, IM_COL32(200, 200, 200, 150), 2);
  ImGui::SameLine(0, 2);
  if (ImGui::SmallButton((doc_.layerPath(cur->id) + "##layerpane").c_str())) ImGui::OpenPopup("layerlist");
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a layer: with objects selected they move to it, else it becomes current");
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) floating_ = true;
  if (!ImGui::BeginPopup("layerlist")) return;
  for (auto& r : layers::tree(doc_, true)) {
    const Layer l = *doc_.layer(r.id);
    ImGui::PushID(int(l.id));
    ImGui::Dummy({r.depth * 14.f, 0});
    ImGui::SameLine(0, 0);
    auto on = icon("on", h * 1.2f);
    auto look = doc_.layerLook(l.id, {});
    bulb(on.c, h, !l.visible ? 0 : look.visible ? 1 : 2);
    if (on.clicked) run([&] { layers::setVisible(doc_, {l.id}, !l.visible); });
    ImGui::SameLine(0, 2);
    auto lk = icon("lock", h * 1.2f);
    padlock(lk.c, h, l.locked ? 1 : look.locked ? 2 : 0);
    if (lk.clicked) run([&] { layers::setLocked(doc_, {l.id}, !l.locked); });
    ImGui::SameLine(0, 2);
    auto sw = icon("sw", h * 1.6f);
    swatch(sw, l.color);
    ImGui::SameLine(0, 4);
    if (ImGui::Selectable(l.name.c_str(), l.id == doc_.state().currentLayer, 0, {180, 0})) run([&] {
        if (!doc_.selection().empty()) {
          std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
          layers::changeObjectLayer(doc_, ids, l.id);
        } else {
          if (!look.visible) throw std::runtime_error("turn the layer on before making it current");
          doc_.setCurrentLayer(l.id);
        }
      });
    if (ImGui::BeginPopupContextItem("m")) {
      std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
      if (ImGui::MenuItem("Select objects")) {
        std::vector<ObjectId> on2;
        for (auto id : layers::objectsOn(doc_, {l.id}, false))
          if (auto o = doc_.get(id); o && doc_.isSelectable(*o)) on2.push_back(id);
        doc_.selectOnly(on2);
      }
      if (ImGui::MenuItem("Change object layer", nullptr, false, !ids.empty())) layers::changeObjectLayer(doc_, ids, l.id);
      if (ImGui::MenuItem("Copy objects to layer", nullptr, false, !ids.empty())) layers::copyObjectsToLayer(doc_, ids, l.id);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  ImGui::EndPopup();
}

}  // namespace ak::app
