// A component's dialog: its pictures with a box for each setting, ticks, saved settings and
// the buttons Tekla users know.
#include "ui.hpp"

#include "../file_dialog.hpp"
#include "../settings.hpp"

#include <akriti/geometry.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/steel.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

namespace ak::app {

namespace {

std::string settingsPlace() {
  const std::u8string u = settingsFolder().u8string();
  return {u.begin(), u.end()};
}

}  // namespace

// The picked components of one number (0: of the first one's).
std::vector<ObjectId> App::steelPickedJoints(int number) const {
  std::vector<ObjectId> out;
  for (ObjectId id : doc_.selection())
    if (const steel::Entity* e = steel::entityOf(doc_, id))
      if (const auto* j = e->as<steel::JointData>()) {
        if (!number) number = j->number;
        if (j->number == number) out.push_back(id);
      }
  return out;
}

// Reads the picked components into the dialog; what differs between them is left blank.
void App::steelDialogGet() {
  SteelUi& ui = steelUi();
  SteelUi::Dialog& d = ui.dialog;
  const steel::ComponentDef* def = steel::componentByNumber(d.number);
  if (!def) return;
  const std::vector<ObjectId> ids = steelPickedJoints(d.number);
  d.values.clear(), d.varies.clear(), d.edited.clear(), d.ticked.clear(), d.used.clear();
  d.got = ids;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const auto* j = steel::entityOf(doc_, ids[i])->as<steel::JointData>();
    for (const steel::Field& f : def->fields) {
      const auto it = j->values.find(f.key);
      const std::string now = it == j->values.end() ? "" : it->second;
      if (!i) d.values[f.key] = now;
      else if (d.values[f.key] != now) d.varies.insert(f.key), d.values[f.key].clear();
    }
    if (!i) try {
        d.used = steel::solveJoint(doc_, ids[i], *j).used;
      } catch (const std::exception&) {   // the fields then show no values worked out
      }
  }
  if (ids.empty()) {
    const auto it = ui.nextValues.find(d.number);
    if (it != ui.nextValues.end()) d.values = it->second;
  }
  for (const steel::Field& f : def->fields)
    if (!d.varies.count(f.key)) d.ticked.insert(f.key);
  d.usedAt = doc_.contentCounter();
}

bool App::steelOpenDialog(int number) {
  if (!number) {
    const std::vector<ObjectId> ids = steelPickedJoints(0);
    if (ids.empty()) return false;
    number = steel::entityOf(doc_, ids.front())->as<steel::JointData>()->number;
  }
  if (!steel::componentByNumber(number)) return false;
  SteelUi& ui = steelUi();
  SteelUi::Dialog& d = ui.dialog;
  d.open = true, d.focus = true;
  d.number = number;
  d.pictures = steel::pictures(number);
  d.setting = "standard", d.saveAs.clear();
  steelDialogGet();
  return true;
}

// Sets the fields named on the picked components, or keeps them for the next ones made.
void App::steelDialogApply(const std::vector<std::string>& keys) {
  SteelUi& ui = steelUi();
  SteelUi::Dialog& d = ui.dialog;
  const std::vector<ObjectId> ids = steelPickedJoints(d.number);
  if (ids.empty()) {
    steel::JointValues& next = ui.nextValues[d.number];
    for (const std::string& key : keys) {
      const auto it = d.values.find(key);
      if (it == d.values.end() || it->second.empty()) next.erase(key);
      else next[key] = it->second;
    }
    print("No component " + std::to_string(d.number) + " is picked: these settings are for the next ones made");
    return;
  }
  try {
    Transaction tx(doc_, "Component settings");   // one step to undo
    const int changed = steel::applyToJoints(doc_, ids, d.number, d.values, keys);
    if (d.setting != "standard") steel::rememberSettings(doc_, d.number, d.setting, steel::loadSettings(settingsPlace(), doc_, d.number, d.setting));
    print(changed ? std::to_string(changed) + (changed == 1 ? " component changed" : " components changed") : "Nothing to change");
  } catch (const std::exception& e) {
    print(e.what());
  }
}

// Numbering setup: what two pieces are compared by, as Tekla's dialog of that name asks.
bool App::steelOpenNumbering() {
  SteelUi& ui = steelUi();
  ui.numbering = steel::project(doc_).numbering;
  ui.numberingOpen = true;
  return true;
}

void App::steelNumberingDialog() {
  if (persona_ != Persona::Structural || !steel_ || !steel_->numberingOpen) return;
  SteelUi& ui = *steel_;
  steel::NumberingSettings& n = ui.numbering;
  const float u = uiPx();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (!ImGui::Begin("Numbering setup###numbering", &ui.numberingOpen,
                    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
    return void(ImGui::End());
  ImGui::SeparatorText("Numbers already given");
  ImGui::Checkbox("Re-use old numbers", &n.reuseOld);
  ImGui::SeparatorText("Pieces get one mark when these are equal");
  ImGui::Checkbox("Holes", &n.holes);
  ImGui::Checkbox("Part name", &n.name);
  ImGui::Checkbox("Welds", &n.welds);
  ImGui::Checkbox("Bolts in assemblies", &n.bolts);
  ImGui::Checkbox("Beam orientation", &n.beamOrientation);
  ImGui::Checkbox("Column orientation", &n.columnOrientation);
  ImGui::SeparatorText("Numbers");
  ImGui::SetNextItemWidth(110 * u);
  ImGui::InputDouble("Tolerance (mm)", &n.tolerance, 0, 0, "%.2f");
  n.tolerance = std::clamp(n.tolerance, 0.01, 50.0);
  ImGui::SetNextItemWidth(110 * u);
  ImGui::InputText("Separator", &n.separator);
  auto apply = [&] {
    try {
      steel::Project p = steel::project(doc_);
      if (p.numbering == n) return;
      p.numbering = n;
      Transaction tx(doc_, "Numbering setup");
      steel::setProject(doc_, p);
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  ImGui::Separator();
  if (ImGui::Button("OK", {70 * u, 0})) apply(), ui.numberingOpen = false;
  ImGui::SameLine();
  if (ImGui::Button("Apply", {70 * u, 0})) apply();
  ImGui::SameLine();
  if (ImGui::Button("Perform numbering")) apply(), runCommandLine("NumberModified");
  ImGui::SameLine();
  if (ImGui::Button("Cancel", {70 * u, 0}) ||
      (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive()))
    ui.numberingOpen = false;
  ImGui::End();
}

void App::steelReportWindow() {
  if (persona_ != Persona::Structural || !steel_ || steel_->reportKind.empty()) return;
  SteelUi& ui = *steel_;
  const bool preview = ui.reportKind == "preview";
  if (ui.reportAt != doc_.contentCounter() + 1) {   // (one more, so that 0 is never current)
    ui.reportAt = doc_.contentCounter() + 1;
    ui.reportNote.clear();
    try {
      if (!preview) {
        ui.report = steel::report(doc_, ui.reportKind);
      } else {
        const steel::NumberResult n = steel::number(doc_, {}, true);   // a look: nothing is changed
        ui.report = {"What numbering would change", {"Piece", "Profile", "Mark of", "Now", "Would be"}, {}};
        for (const steel::NumberChange& c : n.changes) {
          const steel::PartData* p = steel::partOf(doc_, c.id);
          ui.report.rows.push_back({"#" + std::to_string(c.id), p ? p->profile : "", c.assembly ? "assembly" : "part", c.before.empty() ? "-" : c.before,
                                    c.after.empty() ? "-" : c.after});
        }
        ui.reportNote = n.changes.empty() ? "Every mark is up to date."
                                          : "It would give " + std::to_string(n.partMarks) + " part marks and " + std::to_string(n.assemblyMarks) + " assembly marks.";
      }
    } catch (const std::exception& e) {
      ui.report = {}, ui.reportNote = e.what();
    }
  }
  const float u = uiPx();
  const ImVec2 centre = ImGui::GetMainViewport()->GetWorkCenter();
  ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({760 * u, 460 * u}, ImGuiCond_Appearing);
  if (std::exchange(ui.reportFocus, false)) ImGui::SetNextWindowFocus();   // Esc closes it straight away
  bool open = true;
  if (ImGui::Begin(preview ? "Numbering preview###steelreport" : "Reports###steelreport", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    if (!preview) {
      const std::pair<const char*, const char*> kinds[] = {{"assembly", "Assembly list"}, {"assemblyparts", "Assembly part list"}, {"part", "Part list"},
                                                           {"material", "Material list"}, {"bolt", "Bolt list"}, {"weld", "Weld list"},
                                                           {"connection", "Connection list"}, {"drawing", "Drawing list"}};
      const char* now = "";
      for (const auto& [kind, name] : kinds)
        if (ui.reportKind == kind) now = name;
      ImGui::SetNextItemWidth(200 * u);
      if (ImGui::BeginCombo("##kind", now)) {
        for (const auto& [kind, name] : kinds)
          if (ImGui::Selectable(name, ui.reportKind == kind)) ui.reportKind = kind, ui.reportAt = 0;
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      ImGui::BeginDisabled(ui.report.rows.empty());
      if (ImGui::Button("Save as CSV...")) {
        const std::string file = saveFileDialog("Save the list", {{"Table", {"csv"}}}, (std::filesystem::path(steelFolder()) / (ui.report.name + ".csv")).generic_string());
        if (!file.empty()) runCommandLine("SteelReport \"File=" + file + "\" " + ui.reportKind);
      }
      ImGui::SameLine();
      if (ImGui::Button("Copy")) ImGui::SetClipboardText(ui.report.csv().c_str()), print("The list is on the clipboard, for a spreadsheet");
      ImGui::EndDisabled();
    } else if (!ui.report.rows.empty() && ImGui::Button("Perform numbering")) {
      runCommandLine("NumberModified");
    }
    if (!ui.reportNote.empty()) ImGui::TextWrapped("%s", ui.reportNote.c_str());
    if (ui.report.rows.empty() && ui.reportNote.empty()) ImGui::TextDisabled("Nothing in the model for this list yet.");
    const int columns = int(ui.report.columns.size());
    if (columns > 0 && !ui.report.rows.empty() &&
        ImGui::BeginTable(("list " + ui.report.name).c_str(), columns,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInner | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupScrollFreeze(0, 1);
      for (const std::string& c : ui.report.columns) ImGui::TableSetupColumn(c.c_str());
      ImGui::TableHeadersRow();
      ImGuiListClipper clip;
      clip.Begin(int(ui.report.rows.size()));
      while (clip.Step())
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
          ImGui::TableNextRow();
          for (const std::string& cell : ui.report.rows[std::size_t(r)]) ImGui::TableNextColumn(), ImGui::TextUnformatted(cell.c_str());
        }
      ImGui::EndTable();
    }
  }
  // (The command line takes the focus back after a click on the list: that is no reason for Esc to fail.)
  const bool leave = ImGui::IsKeyPressed(ImGuiKey_Escape, false) && (!ImGui::IsAnyItemActive() || (cmdActive_ && input_.empty())) &&
                     session_.status() != CommandSession::Status::Collecting && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  ImGui::End();
  if (!open || leave) ui.reportKind.clear();
}

void App::steelDialog() {
  if (persona_ != Persona::Structural || !steel_ || !steel_->dialog.open) return;
  SteelUi& ui = *steel_;
  SteelUi::Dialog& d = ui.dialog;
  const steel::ComponentDef* def = steel::componentByNumber(d.number);
  if (!def) return void(d.open = false);
  const float u = uiPx();
  const std::vector<ObjectId> ids = steelPickedJoints(d.number);
  if (!ids.empty() && d.usedAt != doc_.contentCounter()) {
    const auto* j = steel::entityOf(doc_, ids.front())->as<steel::JointData>();
    try {
      d.used = steel::solveJoint(doc_, ids.front(), *j).used;
    } catch (const std::exception&) {
      d.used.clear();
    }
    d.usedAt = doc_.contentCounter();
  }
  const float k = std::min(u, (ImGui::GetMainViewport()->WorkSize.y - 210 * u) / float(steel::kPictureHeight));
  const float width = float(steel::kPictureWidth) * k, height = float(steel::kPictureHeight) * k;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (d.focus) ImGui::SetNextWindowFocus(), d.focus = false;
  const std::string title = std::to_string(def->number) + "  " + def->name + "###steeldialog";
  if (!ImGui::Begin(title.c_str(), &d.open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
    return void(ImGui::End());

  // ---- saved settings
  const std::string place = settingsPlace();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Settings");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(170 * u);
  if (ImGui::BeginCombo("##saved", d.setting.c_str())) {
    for (const std::string& name : steel::savedSettings(place, doc_, d.number))
      if (ImGui::Selectable(name.c_str(), name == d.setting)) d.setting = name;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  auto attempt = [&](const auto& what) {
    try {
      what();
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  if (ImGui::Button("Load"))
    attempt([&] {
      const steel::JointValues v = steel::loadSettings(place, doc_, d.number, d.setting);
      for (const steel::Field& f : def->fields) {
        const auto it = v.find(f.key);
        d.values[f.key] = it == v.end() ? "" : it->second;
        d.edited.insert(f.key), d.ticked.insert(f.key);
      }
    });
  ImGui::SameLine();
  ImGui::BeginDisabled(d.setting == "standard");
  if (ImGui::Button("Save")) attempt([&] { steel::saveSettings(place, d.number, d.setting, d.values), print("Saved as " + d.setting); });
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::SetNextItemWidth(130 * u);
  ImGui::InputTextWithHint("##saveas", "new name", &d.saveAs);
  ImGui::SameLine();
  ImGui::BeginDisabled(d.saveAs.empty());
  if (ImGui::Button("Save as"))
    attempt([&] {
      steel::saveSettings(place, d.number, d.saveAs, d.values);
      d.setting = d.saveAs, d.saveAs.clear();
      print("Saved as " + d.setting);
    });
  ImGui::EndDisabled();

  // ---- the state of what is picked
  if (ids.empty()) {
    ImGui::TextDisabled("Nothing picked: what you set here is for the next ones made.");
  } else {
    int bad = 0, failed = 0;
    std::vector<std::string> notes;
    for (ObjectId id : ids) {
      const auto* j = steel::entityOf(doc_, id)->as<steel::JointData>();
      bad += j->state == steel::JointData::Problem, failed += j->state == steel::JointData::Failed;
      for (const std::string& n : j->notes)
        if (std::find(notes.begin(), notes.end(), n) == notes.end()) notes.push_back(n);
    }
    const ImVec4 colour = failed ? ImVec4(0.95f, 0.35f, 0.3f, 1) : bad ? ImVec4(0.95f, 0.7f, 0.15f, 1) : ImVec4(0.25f, 0.7f, 0.3f, 1);
    ImGui::TextColored(colour, "%zu picked: %s", ids.size(), failed ? "failed" : bad ? "check" : "OK");
    for (const std::string& n : notes) {
      // A click on a note brings the component to the screen.
      if (ImGui::Selectable(n.c_str())) runShortcut("Zoom Selected");
    }
    if (!notes.empty() && ImGui::SmallButton("Ask AI to fix this")) {
      std::vector<ObjectId> wrong;
      for (ObjectId id : ids)
        if (steel::entityOf(doc_, id)->as<steel::JointData>()->state != steel::JointData::Ok) wrong.push_back(id);
      doc_.selectOnly(wrong.empty() ? ids : wrong);
      askAssistant("Component " + std::to_string(d.number) + " as picked says: \"" + notes.front() + "\". Fix it, or tell me what would.");
    }
  }

  // ---- the tabs, each the joint's picture with that tab's boxes
  auto box = [&](const steel::Field& f, float w) {
    bool tick = d.ticked.count(f.key) > 0;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {1 * u, 1 * u});
    if (ImGui::Checkbox("##tick", &tick)) {
      if (tick) d.ticked.insert(f.key);
      else d.ticked.erase(f.key);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Ticked: Modify changes this one");
    ImGui::PopStyleVar();
    ImGui::SameLine(0, 3 * u);
    ImGui::SetNextItemWidth(w - ImGui::GetItemRectSize().x - 3 * u);
    std::string& value = d.values[f.key];
    const auto used = d.used.find(f.key);
    const std::string blank = d.varies.count(f.key) && !d.edited.count(f.key) ? "Varies"
                              : used != d.used.end()                          ? "auto " + used->second
                                                                              : f.fallback;
    auto changed = [&] { d.edited.insert(f.key), d.ticked.insert(f.key); };
    auto explain = [&] {   // the box is narrow: the whole of it on a rest of the pointer
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s: %s", f.label.c_str(), value.empty() ? blank.c_str() : value.c_str());
    };
    if (!f.choices.empty()) {
      if (ImGui::BeginCombo("##v", value.empty() ? blank.c_str() : value.c_str())) {
        if (ImGui::Selectable(("Default: " + f.fallback).c_str(), value.empty())) value.clear(), changed();
        for (const std::string& c : f.choices)
          if (ImGui::Selectable(c.c_str(), value == c)) value = c, changed();
        ImGui::EndCombo();
      }
      explain();
    } else {
      if (ImGui::InputTextWithHint("##v", blank.c_str(), &value)) changed();
      explain();
    }
  };
  if (ImGui::BeginTabBar("tabs")) {
    for (const steel::Picture& p : d.pictures) {
      const ImGuiTabItemFlags want = d.wantTab == p.tab ? ImGuiTabItemFlags_SetSelected : 0;
      if (!ImGui::BeginTabItem(p.tab.c_str(), nullptr, want)) continue;
      ImGui::BeginChild("picture", {width, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      const ImVec2 o = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(o, {o.x + width, o.y + height}, IM_COL32(250, 250, 248, 255));
      auto at = [&](double x, double y) { return ImVec2{o.x + float(x) * k, o.y + float(y) * k}; };
      using Role = steel::PictureLine::Role;
      for (const steel::PictureLine& l : p.lines) {
        const ImU32 ink = l.role == Role::Hidden ? IM_COL32(185, 185, 190, 255)
                          : l.role == Role::Made ? IM_COL32(190, 110, 10, 255)
                          : l.role == Role::Bolt ? IM_COL32(40, 90, 200, 255)
                          : l.role == Role::Weld ? IM_COL32(200, 40, 40, 255)
                                                 : IM_COL32(70, 70, 75, 255);
        const float w = l.role == Role::Made ? 1.8f * u : 1.0f * u;
        if (l.role != Role::Hidden) {
          dl->AddLine(at(l.x0, l.y0), at(l.x1, l.y1), ink, w);
          continue;
        }
        const ImVec2 a = at(l.x0, l.y0), b = at(l.x1, l.y1);
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        for (float t = 0; t < len; t += 7 * u) {
          const float e = std::min(len, t + 4 * u);
          dl->AddLine({a.x + (b.x - a.x) * t / len, a.y + (b.y - a.y) * t / len}, {a.x + (b.x - a.x) * e / len, a.y + (b.y - a.y) * e / len}, ink, w);
        }
      }
      const ImU32 dim = IM_COL32(30, 60, 140, 255), lead = IM_COL32(120, 135, 175, 255);
      for (const steel::PictureField& f : p.fields) {
        const bool left = f.bx < steel::kPictureWidth / 2;
        const ImVec2 from{o.x + float(f.bx + (left ? steel::kPictureBoxWidth : 0)) * k, o.y + float(f.by + steel::kPictureBoxHeight / 2) * k};
        ImVec2 to = at(f.x0, f.y0);
        if (f.dimension) {
          const ImVec2 a = at(f.x0, f.y0), b = at(f.x1, f.y1);
          dl->AddLine(a, b, dim, 1.4f * u);
          dl->AddCircleFilled(a, 2.5f * u, dim), dl->AddCircleFilled(b, 2.5f * u, dim);
          to = {(a.x + b.x) / 2, (a.y + b.y) / 2};
        } else {
          dl->AddCircleFilled(to, 2.5f * u, dim);
        }
        dl->AddLine(from, to, lead, 0.8f * u);
      }
      for (const steel::PictureField& f : p.fields) {
        const auto it = std::find_if(def->fields.begin(), def->fields.end(), [&](const steel::Field& x) { return x.key == f.key; });
        if (it == def->fields.end()) continue;
        ImGui::PushID(f.key.c_str());
        const ImVec2 b = at(f.bx, f.by);
        const ImVec2 ts = ImGui::CalcTextSize(it->label.c_str());
        const float tx = std::min(b.x, o.x + width - ts.x - 5 * u);   // a long name stays on the picture
        dl->AddRectFilled({tx, b.y - ts.y - 1 * u}, {tx + ts.x + 4 * u, b.y}, IM_COL32(250, 250, 248, 235));
        dl->AddText({tx + 2 * u, b.y - ts.y - 1 * u}, IM_COL32(20, 20, 20, 255), it->label.c_str());
        ImGui::SetCursorScreenPos(b);
        box(*it, float(steel::kPictureBoxWidth) * k);
        ImGui::PopID();
      }
      ImGui::EndChild();
      ImGui::EndTabItem();
    }
    d.wantTab.clear();
    ImGui::EndTabBar();
  }

  // ---- the buttons
  auto all = [&] {
    std::vector<std::string> keys;
    for (const steel::Field& f : def->fields)
      if (!d.varies.count(f.key) || d.edited.count(f.key)) keys.push_back(f.key);
    return keys;
  };
  if (ImGui::Button("OK", {70 * u, 0})) steelDialogApply(all()), d.open = false;
  ImGui::SameLine();
  if (ImGui::Button("Apply", {70 * u, 0})) steelDialogApply(all());
  ImGui::SameLine();
  if (ImGui::Button("Modify", {70 * u, 0})) steelDialogApply({d.ticked.begin(), d.ticked.end()});
  ImGui::SameLine();
  if (ImGui::Button("Get", {70 * u, 0})) steelDialogGet();
  ImGui::SameLine();
  if (ImGui::Button(d.ticked.empty() ? "Tick all" : "Untick all")) {
    if (d.ticked.empty())
      for (const steel::Field& f : def->fields) d.ticked.insert(f.key);
    else
      d.ticked.clear();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", {70 * u, 0}) ||
      (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive()))
    d.open = false;
  ImGui::End();
}

}  // namespace ak::app
