// The Annotation Styles window, and the settings of selected dimensions, text and hatches in Properties.
#include "app.hpp"

#include <akriti/annotation.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <map>

namespace ak::app {

const std::vector<std::string>& fontFamilies() {
  static const std::vector<std::string> v = [] {
    std::vector<std::string> out{"Arial"};
    for (auto& f : draft::fontNames()) {
      std::string n = f.substr(0, f.rfind('.')), l = n;
      std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
      if (f.size() > 4 && f.compare(f.size() - 4, 4, ".shx") == 0) n = f;  // single-line letters keep their ending
      if (l != "arial") out.push_back(n);
    }
    return out;
  }();
  return v;
}

namespace {
using annotation::StyleField;


// One setting as a control. True when it was changed; the new value is in `value`.
bool control(const StyleField& f, std::string& value, std::map<std::string, std::string>& typing) {
  bool changed = false;
  ImGui::PushID(f.key.c_str());
  switch (f.kind) {
    case StyleField::Toggle: {
      bool on = value == "Yes";
      if (ImGui::Checkbox("##v", &on)) value = on ? "Yes" : "No", changed = true;
      break;
    }
    case StyleField::Font:
    case StyleField::List: {
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##v", value.c_str())) {
        for (auto& c : f.kind == StyleField::Font ? fontFamilies() : f.choices)
          if (ImGui::Selectable(c.c_str(), c == value)) value = c, changed = true;
        ImGui::EndCombo();
      }
      break;
    }
    case StyleField::Colour: {
      Color c = Color::fromHex(value, Color{255, 255, 255});
      float v[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
      ImGui::ColorEdit3("##v", v, ImGuiColorEditFlags_NoInputs);
      if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemEdited())
        value = Color{std::uint8_t(v[0] * 255 + 0.5f), std::uint8_t(v[1] * 255 + 0.5f), std::uint8_t(v[2] * 255 + 0.5f)}.toHex(), changed = true;
      break;
    }
    default: {
      auto it = typing.find(f.key);
      std::string t = it == typing.end() ? value : it->second;
      ImGui::SetNextItemWidth(-1);
      ImGui::InputText("##v", &t, ImGuiInputTextFlags_AutoSelectAll);
      selectWholeOnDoubleClick();
      if (ImGui::IsItemActive()) typing[f.key] = t;
      else if (it != typing.end()) {
        typing.erase(it);
        if (t != value) value = t, changed = true;
      }
    }
  }
  ImGui::PopID();
  return changed;
}

// Which groups of settings mean something for a kind of annotation.
bool groupFits(const std::string& group, const std::string& kind) {
  const bool line = kind == "Linear" || kind == "Aligned" || kind == "Rotated", round = kind == "Radius" || kind == "Diameter";
  if (group == "Text") return kind != "CentreMark";
  if (group == "Dimension lines") return line || round || kind == "Angle" || kind == "CentreMark";
  if (group == "Dimension text") return line || round || kind == "Angle";
  if (group == "Arrows") return line || round || kind == "Angle" || kind == "Leader" || kind == "Area" || kind == "CurveLength" || kind == "Volume";
  if (group == "Lengths" || group == "Second units" || group == "Tolerance") return line || round || kind == "Ordinate" || kind == "CurveLength" || (kind == "Angle" && group == "Tolerance");
  if (group == "Angles") return kind == "Angle";
  if (group == "Areas and volumes") return kind == "Area" || kind == "Volume";
  if (group == "Ordinates") return kind == "Ordinate";
  if (group == "Leaders") return kind == "Leader" || kind == "Area" || kind == "CurveLength" || kind == "Volume" || round;
  return true;
}

bool fieldFits(const std::string& key, const std::string& kind) {
  const bool round = kind == "Radius" || kind == "Diameter", dim = kind != "Text" && kind != "Table" && kind != "Leader" && kind != "Dot";
  if (key == "HorizontalAlign" || key == "VerticalAlign" || key == "WrapWidth") return !dim && kind != "Dot";
  if (key == "BaselineSpacing") return false;  // for dimensions yet to be drawn
  if (key == "CentreMark" || key == "CentreMarkSize") return round || kind == "CentreMark";
  if (key.rfind("Extension", 0) == 0 || key == "LineBeyond") return !round && kind != "CentreMark";
  if (key.rfind("RadialText", 0) == 0) return round;
  if (key == "TextPlace" || key == "TextAngle") return !round;
  if (key == "LeaderArrow" || key == "LeaderArrowSize") return kind == "Leader" || kind == "Area" || kind == "Volume" || kind == "CurveLength";
  return true;
}

// "Wrap at width (0 = no)" shows as "Wrap at width", the rest when the mouse is on it.
void label(const std::string& text, bool strong) {
  auto p = text.find(" (");
  const std::string shown = text.substr(0, p);
  if (strong) ImGui::TextUnformatted(shown.c_str());
  else ImGui::TextDisabled("%s", shown.c_str());
  if (ImGui::IsItemHovered() && (p != std::string::npos || ImGui::CalcTextSize(shown.c_str()).x > ImGui::GetColumnWidth())) ImGui::SetTooltip("%s", text.c_str());
}

void table(const char* id, const std::function<void()>& rows) {
  if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn("a", 0, 0.52f);
  ImGui::TableSetupColumn("b", 0, 0.40f);
  ImGui::TableSetupColumn("c", 0, 0.08f);
  rows();
  ImGui::EndTable();
}
}  // namespace

// ---- Properties of selected dimensions and text ------------------------------------------------

void App::annotationProperties() {
  std::vector<ObjectId> notes, hatches;
  for (auto id : doc_.selection()) {
    auto o = doc_.get(id);
    if (o && o->annotation) notes.push_back(id);
    if (o && hatching::isHatch(*o) && o->drafting->fill) hatches.push_back(id);
  }
  const bool busy = session_.status() == CommandSession::Status::Collecting;
  if (!hatches.empty() && notes.empty()) {
    ImGui::SeparatorText("Hatch");
    auto o = doc_.get(hatches[0]);
    ImGui::Text("%s, scale %g, turned %g\xC2\xB0", o->drafting->hatch.c_str(), o->drafting->fill->scale, o->drafting->fill->angle);
    if (ImGui::Button("Change pattern, scale or colour") && !busy) startCommand("HatchEdit");
  }
  if (notes.empty()) return;
  auto change = [&](const std::string& label, const std::function<void(Annotation&)>& f) {
    try {
      Transaction tx(doc_, label);
      for (auto id : notes) {
        Object m = *doc_.get(id);
        f(*m.annotation);
        annotation::resolve(doc_, *m.annotation);
        m.shape = drafting::build(*m.annotation);
        doc_.replace(id, m);
      }
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  const Annotation a = *doc_.get(notes[0])->annotation;
  ImGui::SeparatorText(notes.size() > 1 ? "Text and dimensions" : a.kind == "Text" ? "Text" : a.kind == "Leader" ? "Leader" : a.kind == "Table" ? "Table" : a.kind == "Dot" ? "Dot" : "Dimension");

  if (notes.size() == 1 && a.kind != "CentreMark") {
    static ObjectId whose = kNoObject;
    static std::string words;
    static bool typing = false;
    if (!typing || whose != notes[0]) words = a.text, whose = notes[0];
    ImGui::InputTextMultiline("##words", &words, {-1, ImGui::GetTextLineHeight() * (a.kind == "Text" || a.kind == "Table" ? 5.f : 2.5f)});
    typing = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit() && words != a.text) change("Edit text", [&](Annotation& n) { n.text = words; });
    if (drafting::isDimension(a)) ImGui::TextDisabled("<> is the measured figure: %s", a.display.c_str());
  }
  ImGui::SetNextItemWidth(-60 * uiPx());
  if (ImGui::BeginCombo("Style", a.style.c_str())) {
    for (auto& s : annotation::styles(doc_))
      if (ImGui::Selectable(s.name.c_str(), s.name == a.style)) change("Annotation style", [&](Annotation& n) { n.style = s.name; });
    ImGui::EndCombo();
  }
  if (ImGui::Button("Edit styles")) showStyles_ = true;
  if (!a.overrides.empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Back to style")) change("Back to style", [](Annotation& n) { n.overrides.clear(); });
  }
  if (a.textAt) {
    ImGui::SameLine();
    if (ImGui::Button("Recentre text")) change("Recentre text", [](Annotation& n) { n.textAt.reset(); });
  }
  static std::map<std::string, std::string> typing;
  std::string group;
  for (auto& f : annotation::styleFields()) {
    if (f.group == group) continue;
    group = f.group;
    if (!groupFits(group, a.kind)) continue;
    if (!ImGui::TreeNodeEx(group.c_str(), group == "Text" ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
    table("settings", [&] {
      for (auto& s : annotation::styleFields()) {
        if (s.group != group || !fieldFits(s.key, a.kind)) continue;
        const bool own = a.overrides.count(s.key) > 0;
        std::string v = annotation::value(a, s.key);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        label(s.label, own);
        ImGui::TableNextColumn();
        if (control(s, v, typing)) change(s.label, [&](Annotation& n) { annotation::override_(n, s.key, v); });
        ImGui::TableNextColumn();
        if (own) {
          ImGui::PushID(s.key.c_str());
          if (ImGui::SmallButton("x")) change(s.label, [&](Annotation& n) { n.overrides.erase(s.key); });
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to the style's setting");
          ImGui::PopID();
        }
      }
    });
    ImGui::TreePop();
  }
}

// ---- the styles window ---------------------------------------------------------------------------

void App::stylesWindow() {
  if (!showStyles_) return;
  const float u = uiPx();
  if (!views_.empty()) ImGui::SetNextWindowPos({views_[0].pos.x + 30 * u, views_[0].pos.y + 30 * u}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({640 * u, 560 * u}, ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Annotation styles", &showStyles_)) {
    ImGui::End();
    return;
  }
  auto all = annotation::styles(doc_);
  static std::string sel, rename;
  static bool renaming = false;
  if (std::none_of(all.begin(), all.end(), [&](auto& s) { return s.name == sel; })) sel = doc_.state().annotationStyle, renaming = false;
  auto attempt = [&](const std::function<void()>& f) {
    try {
      f();
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  ImGui::BeginChild("list", {190 * u, 0}, ImGuiChildFlags_Borders);
  for (auto& s : all) {
    const bool current = s.name == doc_.state().annotationStyle;
    if (renaming && s.name == sel) {
      ImGui::SetNextItemWidth(-1);
      if (ImGui::IsWindowAppearing() || rename == sel) ImGui::SetKeyboardFocusHere();
      if (ImGui::InputText("##rename", &rename, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
        attempt([&] { annotation::rename(doc_, sel, rename), sel = rename; });
        renaming = false;
      }
      continue;
    }
    if (ImGui::Selectable((s.name + (current ? "  (current)" : "")).c_str(), s.name == sel, ImGuiSelectableFlags_AllowDoubleClick)) {
      sel = s.name, renaming = false;
      if (ImGui::IsMouseDoubleClicked(0)) attempt([&] { annotation::setCurrent(doc_, sel); });
    }
  }
  ImGui::Separator();
  if (ImGui::Button("Use for new ones", {-1, 0})) attempt([&] { annotation::setCurrent(doc_, sel); });
  if (ImGui::Button("New", {-1, 0})) ImGui::OpenPopup("new style");
  if (ImGui::BeginPopup("new style")) {
    ImGui::TextDisabled("Start from");
    for (auto& s : annotation::starters())
      if (ImGui::MenuItem(s.name.c_str())) attempt([&] {
          AnnotationStyle k = s;
          k.name = annotation::freeName(doc_, s.name);
          annotation::put(doc_, k);
          sel = k.name;
        });
    ImGui::EndPopup();
  }
  if (ImGui::Button("Copy", {-1, 0})) attempt([&] {
      AnnotationStyle k{annotation::freeName(doc_, sel + " copy"), annotation::settings(doc_, sel)};
      annotation::put(doc_, k);
      sel = k.name;
    });
  ImGui::BeginDisabled(sel == "Default");
  if (ImGui::Button("Rename", {-1, 0})) renaming = true, rename = sel;
  if (ImGui::Button("Delete", {-1, 0})) attempt([&] { annotation::remove(doc_, sel), sel = "Default"; });
  ImGui::EndDisabled();
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("settings", {0, 0}, ImGuiChildFlags_Borders);
  // How it writes a length, before anything is drawn with it.
  Annotation sample;
  sample.kind = "Linear", sample.points = {{0, 0, 0}, {1257.3, 0, 0}, {0, 100, 0}}, sample.style = sel;
  annotation::resolve(doc_, sample);
  sample.text = "<>";
  try {
    drafting::build(sample);
    std::string shown = sample.display;
    std::replace(shown.begin(), shown.end(), '\n', ' ');
    ImGui::Text("1257.3 mm is written %s", shown.c_str());
  } catch (const std::exception&) {
  }
  static std::map<std::string, std::string> typing;
  auto set = annotation::settings(doc_, sel);
  std::string group;
  for (auto& f : annotation::styleFields()) {
    if (f.group == group) continue;
    group = f.group;
    if (!ImGui::CollapsingHeader(group.c_str(), group == "Text" ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
    table("fields", [&] {
      for (auto& s : annotation::styleFields()) {
        if (s.group != group) continue;
        auto it = set.find(s.key);
        std::string v = it == set.end() ? s.standard : it->second;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        label(s.label, true);
        ImGui::TableNextColumn();
        if (control(s, v, typing)) attempt([&] {
            AnnotationStyle k{sel, set};
            k.set[s.key] = annotation::checked(s, v);
            annotation::put(doc_, k);
          });
      }
    });
  }
  ImGui::EndChild();
  ImGui::End();
}

// Window commands of this file.
bool App::notesCommand(const std::string& line) {
  std::string head = line.substr(0, line.find(' '));
  std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (head != "annotationstyles" && head != "dimstyles") return false;
  showStyles_ = true;
  return true;
}

}  // namespace ak::app
