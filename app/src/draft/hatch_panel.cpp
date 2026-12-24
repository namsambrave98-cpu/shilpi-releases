// The window beside HATCH, GRADIENT and HATCHEDIT. It changes what the next area gets and, at once, what this run has filled.
#include "ui.hpp"

#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/note.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ak::app {

using namespace ak::draft;

namespace {
constexpr ImU32 kInk = IM_COL32(222, 227, 233, 255), kAccent = IM_COL32(86, 170, 255, 255), kEdge = IM_COL32(70, 78, 90, 255), kBack = IM_COL32(33, 40, 48, 255);
std::string lowered(std::string s) { for (auto& c : s) c = char(std::tolower((unsigned char)c)); return s; }
std::string triple(std::uint32_t c) { return std::to_string(c >> 16 & 255) + "," + std::to_string(c >> 8 & 255) + "," + std::to_string(c & 255); }
}  // namespace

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
  for (std::size_t i = 0; i + 1 < it->second.size(); i += 2) { P2 a = it->second[i] * f, b = it->second[i + 1] * f; if (dist(a, b) < 1) b.x += 1.5; dl->AddLine({p.x + float(a.x), p.y + z - float(a.y)}, {p.x + float(b.x), p.y + z - float(b.y)}, kInk); }
}

// Metric and in feet, as one of them is what is asked for.
static std::string areaText(double a, const Tables& t) {
  const double m2 = a * drawingMm(t) * drawingMm(t) / 1e6;
  char b[80];
  std::snprintf(b, sizeof b, m2 < 1 ? "%.3f m\xC2\xB2, %.2f sq ft" : "%.2f m\xC2\xB2, %.1f sq ft", m2, m2 * 10.7639104);
  return b;
}

bool DraftUi::hatching() {
  auto& s = ses();
  if (!s.busy() || !s.command()) return false;
  const auto& n = s.command()->name;
  return n == "GRADIENT" || n == "HATCH" || (n == "HATCHEDIT" && s.str.count("hpmade"));
}

void DraftUi::hatchWindow() {
  if (!hatching()) { overHatch_ = false; return; }
  auto& s = ses();
  const Tables& t = d().db.tables();
  const bool editing = s.command()->name == "HATCHEDIT";
  ImGui::SetNextWindowPos({areaPos_.x + areaSize_.x - 12 * ui_, areaPos_.y + 12 * ui_}, ImGuiCond_Appearing, {1, 0});
  ImGui::SetNextWindowSize({330 * ui_, std::min(740 * ui_, areaSize_.y - 24 * ui_)}, ImGuiCond_Appearing);
  bool open = true, changed = false;
  auto key = [&](const char* k) { s.text(k); requests(); };
  auto ready = [&] { return s.ask() && std::find(s.ask()->quiet.begin(), s.ask()->quiet.end(), "Apply now") != s.ask()->quiet.end(); };
  if (!ImGui::Begin(editing ? "Edit hatch###Hatch" : "Hatch###Hatch", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) { ImGui::End(); return; }
  overHatch_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenBlockedByPopup) || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
  s.num["hpaside"] = overHatch_;
  HatchLook look = hatchLook(s);

  // ---- what it is made of
  static const std::pair<const char*, const char*> kinds[] = {{"pattern", "Pattern"}, {"lines", "Lines"}, {"solid", "Solid"}, {"gradient", "Gradient"}};
  const float part = (ImGui::GetContentRegionAvail().x - 3 * 4 * ui_) / 4;
  for (auto& [k, label] : kinds) {
    if (k != kinds[0].first) ImGui::SameLine(0, 4 * ui_);
    const bool on = look.kind == k;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
    if (ImGui::Button(label, {part, 0}) && !on) {
      s.str["hpkind"] = k;
      if (look.kind == "solid" && std::string(k) == "pattern" && sameName(s.str["hpname"], "SOLID")) s.str["hpname"] = "ANSI31";
      changed = true;
    }
    if (on) ImGui::PopStyleColor();
  }
  const float foot = ImGui::GetFrameHeightWithSpacing() * 2 + ImGui::GetTextLineHeightWithSpacing() + 8 * ui_;
  ImGui::BeginChild("body", {0, -foot});
  const float w = ImGui::GetContentRegionAvail().x - 104 * ui_;
  auto row = [&](const char* label, const char* tip = nullptr) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (tip) ImGui::SetItemTooltip("%s", tip);
    ImGui::SameLine(96 * ui_);
  };
  const float z = 52 * ui_;
  auto columns = [&] { return std::max(1, int((ImGui::GetContentRegionAvail().x + 4 * ui_) / (z + 4 * ui_))); };
  if (look.kind == "pattern") {
    static std::string find;
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Find a pattern", &find);
    ImGui::BeginChild("p", {0, 3 * (z + 4 * ui_) + 14 * ui_}, ImGuiChildFlags_Borders);
    int col = 0;
    const int cols = columns();
    const std::string want = lowered(find);
    static std::string shown;
    auto one = [&](const HatchPattern& k) {
      if (k.name == "SOLID" || (!want.empty() && lowered(k.name + " " + k.description).find(want) == std::string::npos)) return;
      if (col++ % cols) ImGui::SameLine(0, 4 * ui_);
      ImGui::PushID(k.name.c_str());
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const bool on = sameName(k.name, look.pattern);
      if (ImGui::InvisibleButton("h", {z, z})) s.str["hpname"] = k.name, shown = k.name, changed = true;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", k.name.c_str(), k.description.c_str());
      if (on && shown != k.name) ImGui::SetScrollHereY(), shown = k.name;
      auto* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, {p.x + z, p.y + z}, kBack);
      if (ImGui::IsItemVisible()) hatchTile(dl, p, z, k);
      dl->AddRect(p, {p.x + z, p.y + z}, on ? kAccent : kEdge, 0.f, on ? 2.f : 1.f);
      ImGui::PopID();
    };
    for (auto& k : hatchPatterns()) one(k);
    if (!col) ImGui::TextDisabled("No pattern by that name.");
    ImGui::EndChild();
    ImGui::TextUnformatted(look.pattern.c_str());
    if (auto* k = hatchPattern(look.pattern)) { ImGui::SameLine(); ImGui::TextDisabled("%s", k->description.c_str()); }
    row("Scale");
    double sc = look.scale;
    if (numberField("##sc", sc, w - 108 * ui_) && sc > 0) s.num["hpscale"] = sc, changed = true;
    ImGui::SameLine();
    const bool fit = !s.num.count("hpscale");
    if (fit) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
    if (ImGui::Button("Fit")) { if (fit) s.num["hpscale"] = look.scale; else s.num.erase("hpscale"), s.num.erase("hpfit"); changed = true; }
    if (fit) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Take the scale from the size of the area");
    ImGui::SameLine(0, 4 * ui_);
    if (ImGui::Button("/2")) s.num["hpscale"] = look.scale / 2, changed = true;
    ImGui::SameLine(0, 4 * ui_);
    if (ImGui::Button("x2")) s.num["hpscale"] = look.scale * 2, changed = true;
  } else if (look.kind == "lines") {
    row("Apart", "The space between the lines, or the size of a tile");
    double k = look.spacing;
    if (lengthField("##ap", k, w - 96 * ui_) && k > 0) s.num["hpspace"] = k, changed = true;
    ImGui::SameLine();
    bool both = look.crossed;
    if (ImGui::Checkbox("Both ways", &both)) s.num["hpdouble"] = both, changed = true;
    const double mm = drawingMm(t);
    static const std::pair<const char*, double> tiles[] = {{"300", 300}, {"600", 600}, {"1200", 1200}, {"1'", 304.8}, {"2'", 609.6}, {"4'", 1219.2}};
    row("Tiles");
    for (auto& [label, size] : tiles) {
      if (label != tiles[0].first) ImGui::SameLine(0, 3 * ui_);
      if (ImGui::SmallButton(label)) s.num["hpspace"] = size / mm, s.num["hpdouble"] = 1, changed = true;
    }
  } else if (look.kind == "gradient") {
    Entity h;
    h.type = EType::Hatch;
    h.block = s.str["hpgrad"];
    Gradient g = gradient(h).value_or(Gradient{});
    const std::string was = g.text();
    static const struct { const char* key; const char* label; } fades[] = {{"LINEAR", "Straight across"}, {"CYLINDER", "Light in the middle"}, {"INVCYLINDER", "Dark in the middle"}, {"SPHERICAL", "Round"}, {"INVSPHERICAL", "Round, turned out"},
          {"HEMISPHERICAL", "Half round"}, {"INVHEMISPHERICAL", "Half round, turned out"}, {"CURVED", "Curved"}, {"INVCURVED", "Curved, turned out"}};
            ImGui::BeginChild("g", {0, 3 * (z + 4 * ui_) + 14 * ui_}, ImGuiChildFlags_Borders);
      int col = 0;
      const int cols = columns();
      const double turn = s.remembered("hpang", 0);
      for (auto& k : fades) {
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
        dl->AddRect(p, {p.x + z, p.y + z}, g.name == k.key ? kAccent : kEdge, 0.f, g.name == k.key ? 2.f : 1.f);
        ImGui::PopID();
      }
    ImGui::EndChild();
    auto pick = [&](const char* id, std::uint32_t& c) {
      float f[3] = {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255};
      if (ImGui::ColorEdit3(id, f, ImGuiColorEditFlags_NoInputs)) c = std::uint32_t(f[0] * 255 + 0.5f) << 16 | std::uint32_t(f[1] * 255 + 0.5f) << 8 | std::uint32_t(f[2] * 255 + 0.5f);
    };
    row("Colours");
    pick("From", g.from);
    ImGui::SameLine();
    pick("to", g.to);
    ImGui::SameLine();
    if (ImGui::SmallButton("Swap")) std::swap(g.from, g.to);
    if (g.text() != was || s.str["hpgrad"].empty()) changed |= g.text() != was, s.str["hpgrad"] = g.text();
  }
  if (look.kind != "solid") {
    row("Angle");
    double an = std::round(look.angle * 180 / kPi * 1e6) / 1e6;
    if (numberField("##an", an, w - 136 * ui_)) s.num["hpang"] = an * kPi / 180, changed = true;
    for (int q : {0, 45, 90, 135}) {
      ImGui::SameLine(0, 4 * ui_);
      if (ImGui::SmallButton((std::to_string(q) + "##a").c_str())) s.num["hpang"] = q * kPi / 180, changed = true;
    }
  }
  if (look.kind == "pattern" || look.kind == "lines") {
    row("Starts from", "Where the pattern begins: a full tile sits there");
    static const std::pair<const char*, const char*> from[] = {{"", "0,0 of the drawing"}, {"corner", "Corner of the area"}, {"middle", "Middle of the area"}};
    const char* now = "Picked point";
    for (auto& [k, label] : from) if (look.origin == k) now = label;
    ImGui::SetNextItemWidth(w - 42 * ui_);
    if (ImGui::BeginCombo("##or", now)) {
      for (auto& [k, label] : from) if (ImGui::Selectable(label, look.origin == k)) s.str["hporigin"] = k, changed = true;
      ImGui::EndCombo();
    }
    ImGui::SameLine(0, 4 * ui_);
    if (ImGui::Button("Pick")) key("Origin");
  }

  // ---- how it shows
  ImGui::SeparatorText("Look");
  {
    Props p = t.current;
    if (const auto& c = s.str["hpcolor"]; !c.empty()) { int ix = kByLayer; std::optional<std::uint32_t> rgb; if (parseColor(c, ix, rgb)) p.color = ix, p.trueColor = rgb; }
    if (look.kind != "gradient") {
      row("Colour");
      if (colorCombo("##co", p, w, true)) s.str["hpcolor"] = colorName(p), changed = true;
    }
    if (look.kind == "pattern" || look.kind == "lines") {
      row("Background", "A colour under the lines");
      ImGui::SetNextItemWidth(w);
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const float h = ImGui::GetFrameHeight();
      if (ImGui::BeginCombo("##ba", look.background ? ("      " + triple(*look.background)).c_str() : "None", ImGuiComboFlags_HeightLargest)) {
        if (ImGui::Selectable("None", !look.background)) s.str["hpback"].clear(), changed = true;
        int ix = 7;
        std::optional<std::uint32_t> rgb = look.background;
        if (colorPopup(ix, rgb, false)) s.str["hpback"] = triple(rgb ? *rgb : indexColor(ix)), changed = true, ImGui::CloseCurrentPopup();
        ImGui::EndCombo();
      }
      if (look.background) ImGui::GetWindowDrawList()->AddRectFilled({at.x + 5 * ui_, at.y + 4 * ui_}, {at.x + h - 3 * ui_, at.y + h - 4 * ui_}, IM_COL32(*look.background >> 16 & 255, *look.background >> 8 & 255, *look.background & 255, 255));
    }
    row("Transparent");
    int through = int(s.remembered("hptrans", -1));
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderInt("##tr", &through, -1, 90, through < 0 ? "By layer" : "%d %%", ImGuiSliderFlags_AlwaysClamp)) s.num["hptrans"] = through, changed = true;
    row("Layer");
    std::string l = s.str["hplayer"].empty() ? t.current.layer : s.str["hplayer"];
    if (layerPicker("##la", l, w)) s.str["hplayer"] = l, changed = true;
  }

  // ---- its edge
  ImGui::SeparatorText("Edge");
  row("Islands", "What happens to outlines inside the area");
  const int isl = int(s.remembered("hpisland", 1));
  static const char* tips[] = {"Filled over", "Left out", "Left out, and what lies in them filled again"};
  for (int i : {1, 2, 0}) {
    if (i != 1) ImGui::SameLine(0, 5 * ui_);
    ImGui::PushID(i);
    const float q = 34 * ui_;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("i", {q, q}) && i != isl) s.num["hpisland"] = i, changed = true;
    ImGui::SetItemTooltip("%s", tips[i]);
    auto* dl = ImGui::GetWindowDrawList();
    const ImU32 in = IM_COL32(86, 130, 176, 255);
    auto box = [&](float m, ImU32 f) { dl->AddRectFilled({p.x + m * ui_, p.y + m * ui_}, {p.x + q - m * ui_, p.y + q - m * ui_}, f); dl->AddRect({p.x + m * ui_, p.y + m * ui_}, {p.x + q - m * ui_, p.y + q - m * ui_}, kInk); };
    dl->AddRectFilled(p, {p.x + q, p.y + q}, kBack);
    box(4, in);
    box(9, i == 0 ? in : kBack);
    box(13, i == 1 ? kBack : in);
    dl->AddRect(p, {p.x + q, p.y + q}, i == isl ? kAccent : kEdge, 0.f, i == isl ? 2.f : 1.f);
    ImGui::PopID();
  }
  row("Close gaps", "Openings up to this wide count as closed");
  double gap = s.remembered("hpgap", 0);
  if (lengthField("##ga", gap, w) && gap >= 0) s.num["hpgap"] = gap;
  auto tick = [&](const char* label, const char* k, double def, const char* tip) {
    bool on = s.remembered(k, def) != 0;
    if (ImGui::Checkbox(label, &on)) s.num[k] = on, changed = true;
    ImGui::SetItemTooltip("%s", tip);
  };
  tick("Follows its edge", "hpassoc", 1, "Filled again when the objects around it change");
  if (!editing) tick("A hatch of its own for each area", "hpsep", 0, "Otherwise all areas picked now make one hatch");
  tick("Behind everything else", "hpbehind", 1, "Otherwise on top");
  ImGui::EndChild();

  // ---- what has been filled, and what to do next
  int areas = 0;
  double total = 0;
  if (auto m = s.str.find("hpmade"); m != s.str.end()) {
    const char* q = m->second.c_str();
    while (*q) {
      char* e = nullptr;
      const Id id = std::strtoull(q, &e, 10);
      if (e == q) break;
      q = *e == ',' ? e + 1 : e;
      if (auto* h = d().db.get(id)) {
        total += area(*h);
        for (auto& a : h->loops) { int in = 0; const P2 at = pointInside(a); for (auto& b : h->loops) in += &a != &b && insideLoop(b, at); areas += in % 2 == 0; }
      }
    }
  }
  ImGui::Separator();
  // A drawing that says inches but counts in decimals is often drawn in millimetres: no size is better than a wrong one.
  const bool unsure = t.lunits < 3 && sameName(t.insunits, "Inches");
  if (areas) ImGui::Text("%d %s%s", areas, areas == 1 ? "area" : "areas", unsure ? "" : (", " + areaText(total, t)).c_str());
  else ImGui::TextDisabled("Move over an area to see it filled");
  const float half = (ImGui::GetContentRegionAvail().x - 4 * ui_) / 2, third = (ImGui::GetContentRegionAvail().x - 8 * ui_) / 3;
  ImGui::BeginDisabled(!ready());
  if (ImGui::Button("Select outline", {half, 0})) key("Select objects");
  ImGui::SetItemTooltip("Fill inside objects you select");
  ImGui::SameLine(0, 4 * ui_);
  if (ImGui::Button("Take from a hatch", {half, 0})) key("Match");
  ImGui::SetItemTooltip("Copy the look of a hatch that is there");
  if (ImGui::Button("Undo", {third, 0})) key("Undo");
  ImGui::SameLine(0, 4 * ui_);
  if (editing) { if (ImGui::Button("Take out", {third, 0})) key("Remove"); ImGui::SetItemTooltip("Pick an area or island to take out"); }
  else if (ImGui::Button("Edge", {third, 0})) key("BOundary");
  if (!editing) ImGui::SetItemTooltip("Draw polylines along the edge");
  ImGui::SameLine(0, 4 * ui_);
  if (ImGui::Button("Done", {third, 0})) open = false;
  ImGui::EndDisabled();
  ImGui::End();
  if (!open) { while (hatching() && s.ask() && !ready()) { s.escape(); if (!s.busy()) break; } if (hatching()) s.enter(); requests(); return; }
  if (changed && ready()) {
    Reply r;
    r.kind = Reply::Key;
    r.s = "Apply now";
    s.answer(r);
    requests();
  }
}

}  // namespace ak::app
