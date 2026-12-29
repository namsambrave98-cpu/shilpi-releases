// The settings of prefs.hpp shown in the Options window: each page lists its fields from the
// table, and the pages with lists of their own (Display Modes, Advanced) are here too.
#include "app.hpp"
#include "file_dialog.hpp"
#include "settings.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
}  // namespace

// One setting with the control its kind asks for. True when it was changed.
bool App::prefWidget(const PrefField& f, float k) {
  const PrefValue v = f.of(prefs_);
  bool changed = false;
  ImGui::PushID(f.key.c_str());
  if (auto* b = std::get_if<bool*>(&v)) {
    changed = ImGui::Checkbox(f.label, *b);
  } else if (auto* c = std::get_if<Rgb*>(&v)) {
    float col[3] = {(*c)->r / 255.f, (*c)->g / 255.f, (*c)->b / 255.f};
    if (ImGui::ColorEdit3(f.label, col, ImGuiColorEditFlags_NoInputs))
      **c = {int(std::lround(col[0] * 255)), int(std::lround(col[1] * 255)), int(std::lround(col[2] * 255))}, changed = true;
  } else if (auto* s = std::get_if<std::string*>(&v)) {
    ImGui::TextUnformatted(f.label);
    if (f.lines) changed = ImGui::InputTextMultiline("##v", *s, {-1, 70 * k});
    else {
      ImGui::SetNextItemWidth(300 * k);
      changed = ImGui::InputText("##v", *s);
    }
  } else if (!f.choices.empty()) {
    int& at = **std::get_if<int*>(&v);
    ImGui::SetNextItemWidth(320 * k);
    if (ImGui::BeginCombo(f.label, f.choices[std::size_t(std::clamp(at, 0, int(f.choices.size()) - 1))])) {
      for (int i = 0; i < int(f.choices.size()); ++i)
        if (ImGui::Selectable(f.choices[std::size_t(i)], i == at) && i != at) at = i, changed = true;
      ImGui::EndCombo();
    }
  } else {
    auto* whole = std::get_if<int*>(&v);
    double x = whole ? **whole : **std::get_if<double*>(&v);
    const double was = x;
    ImGui::SetNextItemWidth(110 * k);
    // A half typed number is not taken until Enter, or until another box is clicked.
    if (ImGui::InputDouble(f.label, &x, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue) || (ImGui::IsItemDeactivatedAfterEdit() && x != was))
      if (x >= f.lo && x <= f.hi) {
        if (whole) **whole = int(std::lround(x));
        else **std::get_if<double*>(&v) = x;
        changed = x != was;
      }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%g to %g", f.lo, f.hi);
  }
  if (f.help[0]) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", f.help);
    ImGui::PopStyleColor();
  }
  ImGui::PopID();
  return changed;
}

bool App::prefPage(const std::string& page, float k) {
  bool changed = false, any = false;
  std::string section;
  for (auto& f : prefFields()) {
    if (page != f.page || f.mode >= 0) continue;
    if (section != f.section) {
      section = f.section;
      if (!section.empty()) ImGui::SeparatorText(section.c_str());
    }
    any = true;
    changed |= prefWidget(f, k);
  }
  if (any) {
    ImGui::Spacing();
    ImGui::PushID("restore");
    if (ImGui::Button("Restore defaults")) {
      resetPrefs(prefs_, page);
      changed = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Puts back the settings listed above under headings of this page");
    ImGui::PopID();
  }
  return changed;
}

void App::displayModePage(float k) {
  ImGui::TextUnformatted("Display mode");
  for (int m = 0; m < kDisplayModes; ++m) {
    ImGui::SameLine();
    ImGui::RadioButton(kDisplayModeNames[m], &modeShown_, m);
  }
  bool changed = false;
  std::string section;
  const ModeStyle& style = prefs_.mode[modeShown_];
  for (auto& f : prefFields()) {
    if (f.mode != modeShown_) continue;
    // Only the colours that the chosen fill uses.
    const std::string end = f.key.substr(f.key.rfind('.') + 1);
    if ((end == "solid" && style.background != 1) || ((end == "top" || end == "bottom") && style.background < 2) ||
        ((end == "topright" || end == "bottomright") && style.background != 3) || (end == "edgesingle" && style.edgeColour != 0) ||
        (end == "facesingle" && style.faces != 1) || ((end == "nakedcolour" || end == "nakedwidth") && style.naked != 1) ||
        ((end == "outlinecolour" || end == "outlinewidth") && !style.outline))
      continue;
    if (section != f.section) section = f.section, ImGui::SeparatorText(section.c_str());
    changed |= prefWidget(f, k);
  }
  ImGui::Spacing();
  if (ImGui::Button("Restore this mode's defaults")) prefs_.mode[modeShown_] = Prefs{}.mode[modeShown_], changed = true;
  ImGui::TextDisabled("A view's own Grid, Edges, Shadows and Ground boxes are in the Display panel.");
  if (changed) savePrefs();
}

// Every setting in one list, by its name in the settings file.
void App::advancedPage(float k) {
  ImGui::SetNextItemWidth(260 * k);
  ImGui::InputTextWithHint("##prefind", "Type to filter", &prefFind_);
  ImGui::SameLine();
  ImGui::Checkbox("Only changed ones", &advancedChanged_);
  ImGui::TextDisabled("Double-click a name to copy it. Press Enter in a value to set it; 1 is on, 0 is off.");
  const auto now = prefValues();
  const std::string find = lower(prefFind_);
  if (!ImGui::BeginTable("all", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) return;
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 0.45f);
  ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
  ImGui::TableHeadersRow();
  std::optional<std::pair<std::string, std::string>> set;
  for (auto& [key, value] : now) {
    const auto was = startValues_.find(key);
    const bool differs = was == startValues_.end() || was->second != value;
    if ((advancedChanged_ && !differs) || (!find.empty() && lower(key).find(find) == std::string::npos)) continue;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushID(key.c_str());
    if (ImGui::Selectable(key.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      ImGui::SetClipboardText(key.c_str());
    ImGui::TableNextColumn();
    std::string text = advancedEdit_ == key ? advancedText_ : value;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##v", &text, ImGuiInputTextFlags_EnterReturnsTrue)) set = {key, text}, advancedEdit_.clear();
    else if (ImGui::IsItemActive()) advancedEdit_ = key, advancedText_ = text;
    else if (advancedEdit_ == key) advancedEdit_.clear();
    ImGui::PopID();
  }
  ImGui::EndTable();
  if (set) {
    auto all = now;
    all[set->first] = set->second;
    useValues(all);
    shortcuts_.clear();  // the keys are worked out again
    savePrefs();
    applyTheme(persona_ != Persona::Draft && lightTheme_);
  }
}

// Short names to and from a text file, one "name command" to a line.
void App::aliasButtons() {
  const std::vector<FileFilter> text{{"Text", {"txt"}}};
  if (ImGui::Button("Export...")) {
    const std::string path = saveFileDialog("Export aliases", text, AK_APP_SLUG "-aliases.txt");
    if (!path.empty()) {
      std::ofstream f(std::filesystem::u8path(path), std::ios::trunc);
      for (auto& [name, command] : aliases_) f << name << ' ' << command << '\n';
      f.flush();
      print(f ? "Aliases written to " + path : "Could not write " + path);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Import...")) {
    const std::string path = openFileDialog("Import aliases", text);
    if (!path.empty()) {
      std::ifstream f(std::filesystem::u8path(path));
      int n = 0;
      for (std::string line; std::getline(f, line);) {
        std::istringstream in(line);
        std::string name, command;
        if (!(in >> name)) continue;
        std::getline(in >> std::ws, command);
        while (!command.empty() && (command.back() == '\r' || command.back() == ' ')) command.pop_back();
        aliases_[lower(name)] = command;
        ++n;
      }
      print("Read " + std::to_string(n) + " short names");
      savePrefs();
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Restore defaults")) ImGui::OpenPopup("aliases back");
  if (ImGui::BeginPopup("aliases back")) {
    ImGui::TextUnformatted("Your own short names are lost.");
    if (ImGui::Button("Restore")) aliases_.clear(), savePrefs(), ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

}  // namespace ak::app
