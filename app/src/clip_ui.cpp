// Clipping planes on screen: their part of the Properties panel (depth, what they cut, in
// which views), and what is drawn beside the rectangle (label, direction, depth).
#include "app.hpp"
#include "layers_panel.hpp"
#include "prop_rows.hpp"

#include <akriti/clipping.hpp>
#include <akriti/layouts.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

void App::clippingProperties(ObjectId id) {
  auto o = doc_.get(id);
  if (!o || !clip::isClippingPlane(*o)) return;
  const ClipOptions q = o->clip.value_or(ClipOptions{});
  auto edit = [&](const char* label, const std::function<void(ClipOptions&)>& f) {
    Transaction tx(doc_, label);
    Object n = *doc_.get(id);
    if (!n.clip) n.clip.emplace();
    f(*n.clip);
    doc_.replace(id, n);
  };
  if (!props::begin("clipping")) return;
  props::row("Label");
  const char* labels[] = {"None", "Dot", "Text"};
  int lab = int(q.label);
  if (ImGui::Combo("##label", &lab, labels, 3)) edit("Clipping plane label", [&](ClipOptions& c) { c.label = ClipOptions::Label(lab); });
  props::row("Custom depth");
  bool deep = q.deep;
  if (ImGui::Checkbox("##deep", &deep)) edit("Clipping depth", [&](ClipOptions& c) { c.deep = deep; });
  props::row("Depth (mm)", !q.deep);
  ImGui::BeginDisabled(!q.deep);
  static double depth = 0;
  static ObjectId of = 0;
  static double shown = -1;
  if (of != id || shown != q.depth) of = id, depth = shown = q.depth;
  ImGui::InputDouble("##depth", &depth, 0, 0, "%.6g");
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    depth = std::max(0.0, depth);
    edit("Clipping depth", [&](ClipOptions& c) { c.depth = depth; });
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("How much stays behind the plane. 0 shows the cut alone.");
  props::row("Direction");
  if (ImGui::Button("Flip")) {
    Transaction tx(doc_, "Flip clipping plane");
    Object n = *o;
    n.shape = n.shape.Reversed();
    doc_.replace(id, n);
  }
  props::end();

  if (props::section("Objects clipped")) {
  int cuts = int(q.cuts);
  bool changed = ImGui::RadioButton("All", &cuts, 0);
  changed |= ImGui::RadioButton("Only the chosen ones", &cuts, 1);
  changed |= ImGui::RadioButton("All but the chosen ones", &cuts, 2);
  if (changed) edit("Objects clipped", [&](ClipOptions& c) { c.cuts = ClipOptions::Cuts(cuts); });
  if (q.cuts != ClipOptions::Cuts::All) {
    ImGui::Indent();
    std::size_t live = 0;
    for (auto x : q.objects) live += doc_.get(x) != nullptr;
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Objects: %zu", live);
    ImGui::SameLine();
    if (ImGui::SmallButton("Choose...")) {
      doc_.selectOnly({id});
      startCommand("ClippingPlaneObjects");
    }
    ImGui::BeginDisabled(!live);
    ImGui::SameLine();
    if (ImGui::SmallButton("Show")) {
      std::vector<ObjectId> ids;
      for (auto x : q.objects)
        if (auto p = doc_.get(x); p && doc_.isSelectable(*p)) ids.push_back(x);
      doc_.selectOnly(ids);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) edit("Objects clipped", [](ClipOptions& c) { c.objects.clear(); });
    ImGui::EndDisabled();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Layers: %zu", q.layers.size());
    ImGui::SameLine();
    if (ImGui::SmallButton("Choose...##layers")) ImGui::OpenPopup("cliplayers");
    ImGui::SameLine();
    ImGui::BeginDisabled(q.layers.empty());
    if (ImGui::SmallButton("Clear##layers")) edit("Layers clipped", [](ClipOptions& c) { c.layers.clear(); });
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("cliplayers")) {
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
      for (auto& l : doc_.state().layers) {
        bool on = q.layers.count(l.id) > 0;
        if (ImGui::Checkbox((doc_.layerPath(l.id) + "##" + std::to_string(l.id)).c_str(), &on))
          edit("Layers clipped", [&](ClipOptions& c) {
            if (on) c.layers.insert(l.id);
            else c.layers.erase(l.id);
          });
      }
      ImGui::PopStyleVar();
      ImGui::EndPopup();
    }
    ImGui::Unindent();
  }

  }
  if (!props::section("Views clipped")) return;
  auto view = [&](const std::string& name, const ViewContext& v) {
    bool on = clip::cutsView(doc_, *doc_.get(id), v);
    if (ImGui::Checkbox(name.c_str(), &on)) clip::setCutsView(doc_, id, v, on);
  };
  for (auto& [k, x0, y0, x1, y1, fl, at, sz] : panes_) view(std::string(render::viewName(views_[std::size_t(k)].cam.kind)) + "##view" + std::to_string(k), {0, 0, k});
  const auto pages = doc_.state().layouts;
  for (auto& l : pages) {
    auto details = layouts::detailsOn(doc_, l.id);
    if (details.empty()) continue;
    ImGui::TextDisabled("%s", l.name.c_str());
    ImGui::Indent();
    for (auto& d : details) view((d->detail->title.empty() ? "Detail" : d->detail->title) + "##d" + std::to_string(d->id), {l.id, d->id});
    ImGui::Unindent();
  }
  if (ImGui::Button("Reset views")) {
    doc_.selectOnly({id});
    runCommandLine("ClearClippingSections AllViews=Yes #" + std::to_string(id) + " enter");
    doc_.selectOnly({id});
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut no view at all");
  ImGui::SameLine();
  if (ImGui::Button("Match...")) ImGui::OpenPopup("clipmatch");
  if (ImGui::BeginPopup("clipmatch")) {
    int n = 0;
    for (auto& [other, x] : ObjectMap(doc_.state().objects)) {
      if (other == id || !clip::isClippingPlane(*x)) continue;
      ++n;
      if (!ImGui::Selectable(((x->name.empty() ? "Clipping plane" : x->name) + "##" + std::to_string(other)).c_str())) continue;
      Transaction tx(doc_, "Match clipping plane");
      Object m = *doc_.get(id);
      m.clip = x->clip, m.plot.section = x->plot.section, m.userText[clip::kKey] = x->userText.at(clip::kKey);
      doc_.replace(id, m);
      for (auto& l : pages)
        for (auto& d : layouts::detailsOn(doc_, l.id)) {
          const ViewContext v{l.id, d->id};
          const bool on = clip::cutsView(doc_, *doc_.get(other), v);
          if (on != clip::cutsView(doc_, *doc_.get(id), v)) clip::setCutsView(doc_, id, v, on);
        }
    }
    if (!n) ImGui::TextDisabled("There is no other clipping plane.");
    ImGui::EndPopup();
  }
}

void App::drawClipping(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) {
  if (v.opt.view.space() != 0 || v.opt.printDisplay) return;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  for (auto& o : *doc_.special()) {
    const ObjectId id = o->id;
    if (!clip::isClippingPlane(*o) || !doc_.isVisible(*o, v.opt.view)) continue;
    const bool sel = doc_.selection().count(id) > 0;
    const bool labelled = o->clip && o->clip->label != ClipOptions::Label::None && !o->name.empty();
    if (!sel && !labelled) continue;
    const clip::ClipPlane p = clip::planeOf(*o);
    std::vector<Vec3> c = clip::corners(*o);
    if (c.size() < 3) continue;
    const double size = (c[1] - c[0]).length() + (c[2] - c[1]).length();
    Color k = sel ? v.opt.selection : doc_.displayColor(*o, v.opt.view);
    const ImU32 ink = IM_COL32(k.r, k.g, k.b, 255);
    // Two triangles point to the side that stays, as in Rhino.
    for (std::size_t at : {std::size_t(0), std::size_t(2)}) {
      const Vec3 along = (c[(at + 1) % c.size()] - c[at]).normalized();
      ImVec2 a, b, t;
      const double s = size * 0.02;
      if (proj(c[at], a) && proj(c[at] + along * s * 2, b) && proj(c[at] + along * s - p.normal * (s * 2), t)) dl->AddTriangleFilled(a, b, t, ink);
    }
    if (sel && p.options.deep && p.options.depth > 0) {
      const Vec3 back = p.normal * -p.options.depth;
      auto dashed = [&](const Vec3& from, const Vec3& to) {
        ImVec2 a, b;
        if (!proj(from, a) || !proj(to, b)) return;
        const float len = std::hypot(b.x - a.x, b.y - a.y), step = 8 * uiPx();
        if (len > 20000) return;
        for (float s = 0; s < len; s += step) {
          const float e = std::min(len, s + step * 0.5f);
          dl->AddLine({a.x + (b.x - a.x) * s / len, a.y + (b.y - a.y) * s / len}, {a.x + (b.x - a.x) * e / len, a.y + (b.y - a.y) * e / len}, ink, uiPx());
        }
      };
      for (std::size_t i = 0; i < c.size(); ++i) {
        dashed(c[i] + back, c[(i + 1) % c.size()] + back);
        dashed(c[i], c[i] + back);
      }
    }
    if (labelled) {
      ImVec2 a;
      if (!proj(c[0], a)) continue;
      const ImVec2 ts = ImGui::CalcTextSize(o->name.c_str());
      if (o->clip->label == ClipOptions::Label::Dot) {
        const ImVec2 pad{5 * uiPx(), 2 * uiPx()};
        dl->AddRectFilled({a.x - ts.x / 2 - pad.x, a.y - ts.y / 2 - pad.y}, {a.x + ts.x / 2 + pad.x, a.y + ts.y / 2 + pad.y}, ink, 8 * uiPx());
        const bool light = k.r * 0.3 + k.g * 0.59 + k.b * 0.11 > 140;
        dl->AddText({a.x - ts.x / 2, a.y - ts.y / 2}, light ? IM_COL32(20, 20, 20, 255) : IM_COL32(255, 255, 255, 255), o->name.c_str());
      } else {
        dl->AddText({a.x + 4 * uiPx(), a.y - ts.y - 4 * uiPx()}, ink, o->name.c_str());
      }
    }
  }
}

}  // namespace ak::app
