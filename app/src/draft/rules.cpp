// Constraints on screen: the signs beside objects, the named sizes, and the list of them.
#include "ui.hpp"

#include "icons.hpp"

#include <akriti/draft/constrain.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/text.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace ak::app {

using namespace ak::draft;

namespace {
bool pale(std::uint32_t c) { return ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) > 1280; }
}  // namespace

// The sizes, drawn with the drawing but always at the same height on screen.
void DraftUi::drawRules(const Placement& v) {
  auto& db = d().db;
  signs_.clear();
  const auto& all = db.tables().constraints;
  if (!prefs_.rules || all.empty()) { rulesBatch_.count = 0; rulesKey_ = 0; return; }
  const bool lit = !d().shown().empty() || pale(std::uint32_t(prefs_.background));
  std::vector<Piece> p;
  DisplayOptions o;
  o.pixel = v.pixel;
  o.origin = d().view().center;
  o.background = lit ? 0xFFFFFF : 0x202830;
  const double h = 11 * double(ui_) * ImGui::GetIO().DisplayFramebufferScale.x * v.pixel;
  const std::uint64_t key = (db.change() * 1000003 + std::uint64_t(cur_)) * 31 + std::uint64_t(v.pixel * 1e7) + std::uint64_t(std::llabs((long long)(o.origin.x * 10 / v.pixel))) * 7 + std::uint64_t(std::llabs((long long)(o.origin.y * 10 / v.pixel))) + lit;
  const bool fresh = key != rulesKey_;
  rulesKey_ = key;
  if (fresh) sizeSpots_.clear();
  if (fresh) for (std::size_t i = 0; i < all.size(); ++i) {
    const auto& c = all[i];
    if (c.name.empty() || c.at.empty()) continue;
    auto* e = db.get(c.at[0].id);
    if (!e || e->space != db.space || !db.visible(c.at[0].id)) continue;
    for (Entity q : sizeShape(c, db, h)) {
      q.props = {};
      q.props.trueColor = lit ? 0x5B6B7C : 0x9FB4C8;
      if (q.type == EType::Text || q.type == EType::MText) sizeSpots_.push_back({bounds(q), int(i)});
      display(q, db.tables(), o, p);
    }
  }
  if (fresh) canvas_.upload(rulesBatch_, p, o.origin);
}

void DraftUi::rulesOverlay(ImDrawList* dl) {
  auto& db = d().db;
  const auto& all = db.tables().constraints;
  if (!prefs_.rules || all.empty()) return;
  const bool lit = !d().shown().empty() || pale(std::uint32_t(prefs_.background));
  const ImU32 back = lit ? IM_COL32(236, 240, 244, 235) : IM_COL32(52, 60, 70, 235), rim = lit ? IM_COL32(150, 160, 172, 255) : IM_COL32(96, 108, 122, 255), ink = lit ? IM_COL32(50, 60, 72, 255) : IM_COL32(222, 228, 235, 255), blue = IM_COL32(86, 170, 255, 255);
  const ImVec2 m = ImGui::GetMousePos();
  int over = -1;
  // Named sizes: a frame when pointed at.
  for (auto& [b, i] : sizeSpots_) {
    const ImVec2 p = toScreen({b.lo.x, b.hi.y}), q = toScreen({b.hi.x, b.lo.y});
    const float g = 3 * ui_;
    ImVec2 lo{std::min(p.x, q.x) - g, std::min(p.y, q.y) - g}, hi{std::max(p.x, q.x) + g, std::max(p.y, q.y) + g};
    signs_.push_back({lo, hi, i});
  }
  std::map<std::pair<Id, int>, int> beside;
  const float s = 17 * ui_;
  std::size_t shown = 0;
  for (std::size_t i = 0; i < all.size() && shown < 600; ++i) {
    const auto& c = all[i];
    if (!c.name.empty()) continue;
    for (std::size_t k = 0; k < c.at.size(); ++k) {
      const auto& r = c.at[k];
      auto* e = db.get(r.id);
      if (!e || e->space != db.space || !db.visible(r.id)) continue;
      if (c.kind == "Coincident") {                        // one small square where they meet
        if (r.part < 0 || (k > 0 && c.at[0].part >= 0)) continue;
        const ImVec2 q = toScreen(*placeOf(*e, r.part));
        const float g = 3.5f * ui_;
        dl->AddRectFilled({q.x - g, q.y - g}, {q.x + g, q.y + g}, blue);
        signs_.push_back({{q.x - 5 * ui_, q.y - 5 * ui_}, {q.x + 5 * ui_, q.y + 5 * ui_}, int(i)});
        ++shown;
        continue;
      }
      ImVec2 at;
      if (auto p = placeOf(*e, r.part)) { at = toScreen(*p); at.x += 7 * ui_; at.y -= s + 7 * ui_; }
      else if (auto q = sideAt(*e, r.part)) {
        const ImVec2 a = toScreen(q->first), b = toScreen(q->second);
        const float l = std::max(std::hypot(b.x - a.x, b.y - a.y), 1.f);
        if (l < 2 * s) continue;                           // too small to say anything about
        ImVec2 n{(b.y - a.y) / l, -(b.x - a.x) / l};
        if (n.y > 0.01f || (std::fabs(n.y) <= 0.01f && n.x < 0)) n = {-n.x, -n.y};
        at = {(a.x + b.x) / 2 + n.x * s - s / 2, (a.y + b.y) / 2 + n.y * s - s / 2};
      } else if (e->radius > 0) { at = toScreen(e->p() + P2{0, e->radius}); at.x -= s / 2; at.y -= s + 4 * ui_; }
      else { at = toScreen(e->p()); at.x += 5 * ui_; at.y -= s + 5 * ui_; }
      at.x += float(beside[{r.id, r.part}]++) * (s + 1);
      if (at.x > areaPos_.x + areaSize_.x || at.y > areaPos_.y + areaSize_.y || at.x + s < areaPos_.x || at.y + s < areaPos_.y) continue;
      ++shown;
      signs_.push_back({at, {at.x + s, at.y + s}, int(i)});
      const bool here = m.x >= at.x && m.x < at.x + s && m.y >= at.y && m.y < at.y + s;
      dl->AddRectFilled(at, {at.x + s, at.y + s}, back, 3 * ui_);
      dl->AddRect(at, {at.x + s, at.y + s}, here ? blue : rim, 3 * ui_);
      drawIcon(dl, ("GC" + lower(c.kind)).c_str(), {at.x + 2 * ui_, at.y + 2 * ui_}, s - 4 * ui_, ink, blue);
    }
  }
  if (over_ && !ses().busy()) for (auto& q : signs_) if (m.x >= q.lo.x && m.x < q.hi.x && m.y >= q.lo.y && m.y < q.hi.y) over = q.at;
  if (over < 0 && rule_ < 0) return;
  // Everything the one pointed at is about.
  const int tell = rule_ >= 0 && rule_ < int(all.size()) ? rule_ : over;
  if (tell < 0) return;
  for (auto& q : signs_) if (q.at == tell) dl->AddRect(q.lo, q.hi, blue, 3 * ui_, 0, 2 * ui_);
  for (auto& r : all[std::size_t(tell)].at) if (auto* e = db.get(r.id)) {
    if (auto s2 = sideAt(*e, r.part)) dl->AddLine(toScreen(s2->first), toScreen(s2->second), blue, 2.5f * ui_);
    else if (auto p = placeOf(*e, r.part)) dl->AddCircle(toScreen(*p), 6 * ui_, blue, 0, 2 * ui_);
    else if (e->radius > 0) dl->AddCircle(toScreen(e->p()), float(e->radius / d().view().pixel), blue, 0, 2 * ui_);
  }
  if (rule_ < 0) for (auto& k : constraintKinds()) if (k.name == all[std::size_t(over)].kind) ImGui::SetTooltip("%s\n%s", all[std::size_t(over)].name.empty() ? k.name : sizeText(all[std::size_t(over)], db.tables()).c_str(), all[std::size_t(over)].name.empty() ? k.about : "Click to change it");
}

// A click on a sign or a size. True when it was one.
bool DraftUi::ruleClicked() {
  const ImVec2 m = ImGui::GetMousePos();
  for (auto i = signs_.rbegin(); i != signs_.rend(); ++i) if (m.x >= i->lo.x && m.x < i->hi.x && m.y >= i->lo.y && m.y < i->hi.y) {
    const auto& c = d().db.tables().constraints[std::size_t(i->at)];
    rule_ = i->at;
    ruleText_ = c.worth;
    ruleOpen_ = true;
    return true;
  }
  return false;
}
void DraftUi::ruleMenu() {
  if (ruleOpen_) ImGui::OpenPopup("rule"), ruleOpen_ = false;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {9 * ui_, 8 * ui_});
  const bool open = ImGui::BeginPopup("rule");
  ImGui::PopStyleVar();
  if (open) {
    const auto all = d().db.tables().constraints;
    if (rule_ < 0 || rule_ >= int(all.size())) ImGui::CloseCurrentPopup();
    else {
      const Constraint& c = all[std::size_t(rule_)];
      if (c.name.empty()) for (auto& k : constraintKinds()) { if (k.name == c.kind) ImGui::TextDisabled("%s", k.about); }
      else {
        ImGui::TextUnformatted(c.name.c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170 * ui_);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (ImGui::InputText("##v", &ruleText_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) { setSize(c.name, ruleText_); ImGui::CloseCurrentPopup(); }
        ImGui::TextDisabled("A number, or a sum such as width/2 + 18");
      }
      if (ImGui::Selectable("Delete it")) {
        Tables t = d().db.tables();
        t.constraints.erase(t.constraints.begin() + rule_);
        if (std::string why; !workOutSizes(t, why)) print("Another size is worked out from it. " + why);
        else changeTables("Delete constraint", [&](Tables& q) { q = t; });
      }
      if (ImGui::Selectable("All sizes...")) parameters_ = true;
    }
    ImGui::EndPopup();
  } else rule_ = -1;
}

bool DraftUi::setSize(const std::string& name, const std::string& worth) {
  Tables t = d().db.tables();
  for (auto& p : t.parameters) if (p.name == name) p.worth = worth;
  for (auto& p : t.constraints) if (!p.name.empty() && p.name == name) p.worth = worth;
  return keepSizes(t);
}
bool DraftUi::keepSizes(const Tables& t) {
  if (ses().busy()) ses().escape();
  std::string why;
  edit("PARAMETERS", [&] { why = setSizes(d().db, t); });
  if (!why.empty()) print(why);
  return why.empty();
}

// PARAMETERS
void DraftUi::parametersWindow() {
  if (!parameters_) return;
  if (beginWindow("Named sizes", &parameters_, {460, 340}, ui_)) {
    const Tables& now = d().db.tables();
    static std::string text, kept;                         // what is being typed, and in which box
    if (ImGui::BeginTable("t", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable, {0, -34 * ui_})) {
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1);
      ImGui::TableSetupColumn("Number or sum", ImGuiTableColumnFlags_WidthStretch, 1.6f);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.9f);
      ImGui::TableSetupColumn("##x", ImGuiTableColumnFlags_WidthFixed, 26 * ui_);
      ImGui::TableHeadersRow();
      std::function<void()> then;
      auto cell = [&](const std::string& id, const std::string& is, const std::function<void(const std::string&)>& to) {
        ImGui::PushID(id.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        std::string buf = kept == id ? text : is;
        ImGui::InputText("##c", &buf);
        if (ImGui::IsItemActive()) kept = id, text = buf;
        if (ImGui::IsItemDeactivatedAfterEdit() && buf != is) then = [to, buf] { to(buf); };
        if (ImGui::IsItemDeactivated()) kept.clear();
        ImGui::PopID();
      };
      auto row = [&](const std::string& name, const std::string& worth, double value, bool angle, bool own) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        cell("n" + name, name, [this, name](const std::string& to) { run("-PARAMETERS Rename;" + name + ";" + to + ";"); });
        ImGui::TableNextColumn();
        cell("w" + name, worth, [this, name](const std::string& to) { setSize(name, to); });
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted((formatLength(value, 2, 4) + (angle ? "\xC2\xB0" : "")).c_str());
        ImGui::TableNextColumn();
        ImGui::PushID(name.c_str());
        if (ImGui::SmallButton("x")) then = [this, name] {
          Tables t = d().db.tables();
          std::erase_if(t.parameters, [&](auto& p) { return p.name == name; });
          std::erase_if(t.constraints, [&](auto& p) { return p.name == name; });
          keepSizes(t);
        };
        ImGui::SetItemTooltip(own ? "Delete it" : "Delete it; the objects are free to change again");
        ImGui::PopID();
      };
      for (auto& p : now.parameters) row(p.name, p.worth, p.value, false, true);
      for (auto& c : now.constraints) if (!c.name.empty()) row(c.name, c.worth, c.value, c.kind == "Angle", false);
      ImGui::EndTable();
      if (then) then();
    }
    if (ImGui::Button("New size")) { Tables t = d().db.tables(); t.parameters.push_back({freeName(t, "size"), "1", 1}); keepSizes(t); }
    ImGui::SetItemTooltip("One of your own, to use in the sums of others");
    ImGui::SameLine();
    ImGui::TextDisabled("Sums can use the names, as in width/2 - 18");
  }
  ImGui::End();
}

}  // namespace ak::app
