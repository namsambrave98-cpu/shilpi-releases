#include "gh_panel.hpp"

#include "file_dialog.hpp"
#include "gh_setup.hpp"

#include <akriti/commands.hpp>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

namespace ak::app {

using link::GhInput;
using link::GrasshopperLink;

namespace {

constexpr ImVec4 kGood{0.45f, 0.80f, 0.45f, 1}, kWait{0.90f, 0.70f, 0.30f, 1}, kBad{0.95f, 0.45f, 0.38f, 1};

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string fileName(const std::string& p) {
  auto i = p.find_last_of("/\\");
  return i == std::string::npos ? p : p.substr(i + 1);
}
std::string counted(std::size_t n, const char* one) {
  return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
}

const std::pair<const char*, const char*> kCommands[] = {
    {"Grasshopper", "Show or hide the Grasshopper window"},
    {"GrasshopperOpen", "Open a .gh file in Grasshopper and use it here: GrasshopperOpen <path>"},
    {"GrasshopperPlayer", "Run a .gh file once and keep its result as ordinary objects: GrasshopperPlayer <path>"},
    {"GrasshopperUse", "Use a definition that is open in Grasshopper: GrasshopperUse <name>"},
    {"GrasshopperSet", "Set an input: GrasshopperSet <input> <value>"},
    {"GrasshopperInput", "Give an input the selected objects: GrasshopperInput <input>"},
    {"GrasshopperBake", "Keep a copy of the Grasshopper result as ordinary objects"},
    {"GrasshopperOff", "Stop using the definition and leave its last result in the model"}};

}  // namespace

GrasshopperPanel::GrasshopperPanel(Document& doc, Print print) : doc_(doc), print_(std::move(print)) {
  // Listed so the command line knows and completes them; command() below runs them.
  auto& r = CommandRegistry::instance();
  for (auto& [n, help] : kCommands) {
    CommandDef d;
    d.name = n;
    d.help = help;
    d.group = "Grasshopper";
    d.persona = Persona::All;
    d.modifiesDocument = false;
    d.run = [](CommandContext&) { throw std::runtime_error("this works in the app"); };
    r.add(std::move(d));
  }
}

void GrasshopperPanel::show(bool on) {
  open_ = on;
  if (!on || link_.state() != GrasshopperLink::State::Off) return;
  try {
    link_.start();
  } catch (const std::exception& e) {
    say_ = std::string("The link could not start: ") + e.what();
  }
}

void GrasshopperPanel::documentReplaced() {
  link_.documentReplaced();
  say_.clear();
  if (auto p = GrasshopperLink::rememberedPath(doc_); !p.empty()) {
    show();
    print_("This model has a result from Grasshopper (" + fileName(p) + "). It stays as it is until you open that file again.");
  }
}

// ---- commands -------------------------------------------------------------------------------------

bool GrasshopperPanel::command(const std::string& line) {
  auto a = splitArgs(line);
  if (a.empty()) return false;
  const std::string c = lower(a[0]);
  if (c.rfind("grasshopper", 0) != 0) return false;
  auto rest = [&] {
    auto i = line.find_first_not_of(' ', line.find(a[0]) + a[0].size());
    std::string s = i == std::string::npos ? "" : line.substr(i);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
  };
  if (c == "grasshopper") {
    show(!open_);
    return true;
  }
  bool known = false;
  for (auto& k : kCommands) known = known || c == lower(k.first);
  if (!known) return false;
  show();
  if (c == "grasshopperopen") {
    if (rest().empty()) openDialog();
    else link_.open(rest());
    if (!link_.error().empty()) print_(link_.error());
    return true;
  }
  if (c == "grasshopperplayer") {
    std::string p = rest();
    if (p.empty()) p = openFileDialog("Run a Grasshopper definition", {{"Grasshopper", {"gh", "ghx"}}});
    if (p.empty()) return true;
    toPlay_ = p;
    print_("Running " + fileName(p) + (link_.state() == GrasshopperLink::State::Connected ? "" : ". It starts when Grasshopper is open in Rhino on this computer"));
    return true;
  }
  if (c == "grasshopperuse") {
    for (auto& d : link_.documents())
      if (lower(d.name) == lower(rest())) {
        link_.attach(d.id);
        return true;
      }
    std::string names;
    for (auto& d : link_.documents()) names += (names.empty() ? "" : ", ") + d.name;
    print_(names.empty() ? "No definition is open in Grasshopper." : "Open in Grasshopper: " + names);
    return true;
  }
  if (!link_.definition()) {
    print_("No Grasshopper definition is in use.");
    return true;
  }
  if (c == "grasshopperset" || c == "grasshopperinput") {
    // Names may have spaces: the longest input name the line starts with wins.
    std::string text = rest(), value;
    GhInput* in = nullptr;
    std::size_t best = 0;
    for (auto& i : link_.definition()->inputs)
      if (i.name.size() >= best && lower(text).rfind(lower(i.name), 0) == 0 &&
          (text.size() == i.name.size() || text[i.name.size()] == ' ')) {
        in = link_.input(i.id);
        best = i.name.size();
      }
    if (!in) {
      std::string names;
      for (auto& i : link_.definition()->inputs) names += (names.empty() ? "" : ", ") + i.name;
      print_("Inputs: " + names);
      return true;
    }
    if (best < text.size()) value = text.substr(text.find_first_not_of(' ', best));
    if (c == "grasshopperinput") {
      useSelection(*in);
      return true;
    }
    switch (in->kind) {
      case GhInput::Kind::Number:
      case GhInput::Kind::Integer: {
        char* end = nullptr;
        double v = std::strtod(value.c_str(), &end);
        if (end == value.c_str()) print_(in->name + " needs a number.");
        else link_.setNumber(in->id, v);
        break;
      }
      case GhInput::Kind::Toggle: {
        std::string v = lower(value);
        link_.setToggle(in->id, v == "yes" || v == "on" || v == "true" || v == "1");
        break;
      }
      case GhInput::Kind::Choice:
        for (int k = 0; k < int(in->choices.size()); ++k)
          if (lower(in->choices[k]) == lower(value)) link_.setChoice(in->id, k);
        break;
      case GhInput::Kind::Text: link_.setText(in->id, value); break;
      case GhInput::Kind::Geometry: print_(in->name + " takes objects: select them, then GrasshopperInput " + in->name); break;
    }
    return true;
  }
  if (c == "grasshopperbake") bake();
  else if (c == "grasshopperoff") link_.detach(doc_, false);
  return true;
}

void GrasshopperPanel::openDialog() {
  std::string p = openFileDialog("Open a Grasshopper definition", {{"Grasshopper", {"gh", "ghx"}}});
  if (!p.empty()) link_.open(p);
}

void GrasshopperPanel::useSelection(GhInput& in) {
  std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
  if (ids.empty()) {
    say_ = "Select objects in the model first, then press Use selection.";
    return;
  }
  say_ = link_.setObjects(doc_, in.id, ids);
}

void GrasshopperPanel::bake() {
  auto made = link_.bake(doc_);
  say_ = made.empty() ? "There is nothing to bake." : "Baked " + counted(made.size(), "object") + " on the current layer.";
  print_(say_);
}

// ---- the window --------------------------------------------------------------------------------------

void GrasshopperPanel::frame(float scale) {
  link_.update(doc_);
  if (link_.error() != lastError_) {
    lastError_ = link_.error();
    if (!lastError_.empty()) print_("Grasshopper: " + lastError_);
  }
  if (!toPlay_.empty() && link_.state() == GrasshopperLink::State::Connected) {
    if (link_.definition()) link_.detach(doc_, false);
    link_.open(toPlay_);
    toPlay_.clear(), playing_ = true;
  }
  if (playing_ && !link_.error().empty()) playing_ = false;
  if (playing_ && link_.definition() && !link_.solving() && link_.lastSolveMs() > 0) {
    playing_ = false;
    bake();
    link_.detach(doc_, true);
  }
  if (open_) window(scale);
}

void GrasshopperPanel::window(float s) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize({370 * s, 520 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({vp->WorkPos.x + 165 * s, vp->WorkPos.y + 70 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSizeConstraints({280 * s, 160 * s}, {vp->WorkSize.x, vp->WorkSize.y});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  bool on = open_;
  if (ImGui::Begin("Grasshopper", &on, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    const auto st = link_.state();
    const bool connected = st == GrasshopperLink::State::Connected;
    ImGui::AlignTextToFramePadding();
    if (connected) {
      if (link_.solving()) ImGui::TextColored(kWait, "Solving...");
      else ImGui::TextColored(kGood, "Connected");
      ImGui::SameLine();
      ImGui::TextDisabled("%s", link_.program().c_str());
    } else {
      ImGui::TextColored(kWait, st == GrasshopperLink::State::Off ? "The link is off" : "Waiting for Grasshopper");
    }
    ImGui::Separator();
    if (auto* d = link_.definition()) {
      ImGui::TextUnformatted(d->name.c_str());
      if (ImGui::IsItemHovered() && !d->path.empty()) ImGui::SetTooltip("%s", d->path.c_str());
      if (ImGui::Button("Bake")) bake();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keep a copy of the result as ordinary objects on the current layer");
      ImGui::SameLine();
      ImGui::BeginDisabled(!connected);
      if (ImGui::Button("Solve again")) link_.solveAgain();
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Close")) ImGui::OpenPopup("close");
      if (ImGui::BeginPopup("close")) {
        if (ImGui::MenuItem("Leave the result in the model")) link_.detach(doc_, false);
        if (ImGui::MenuItem("Remove the result")) link_.detach(doc_, true);
        ImGui::EndPopup();
      }
    }
    ImGui::BeginChild("body", {0, (say_.empty() && link_.error().empty()) ? 0.f : -ImGui::GetTextLineHeightWithSpacing() * 2.4f});
    if (link_.definition()) {
      ImGui::BeginDisabled(!connected);
      inputs(s);
      ImGui::EndDisabled();
      results(s);
    } else if (connected) {
      choose(s);
    }
    if (!connected) waiting(s);
    ImGui::EndChild();
    if (!link_.error().empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, kBad);
      ImGui::TextWrapped("%s", link_.error().c_str());
      ImGui::PopStyleColor();
    } else if (!say_.empty()) {
      ImGui::TextWrapped("%s", say_.c_str());
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
  if (!on) open_ = false;
}

void GrasshopperPanel::waiting(float s) {
  static ghsetup::PlugIn plugIn = ghsetup::plugIn();
  static double checked = ImGui::GetTime();
  if (ImGui::GetTime() - checked > 2) {
    plugIn = ghsetup::plugIn();
    checked = ImGui::GetTime();
  }
  ImGui::Dummy({0, 4 * s});
  ImGui::PushTextWrapPos();
  ImGui::TextUnformatted("Definitions run in the Rhino on this computer. " AK_APP_NAME " shows their sliders here and their result in the model.");
  ImGui::Dummy({0, 4 * s});
  if (plugIn == ghsetup::PlugIn::Missing || plugIn == ghsetup::PlugIn::Older) {
    ImGui::TextUnformatted(plugIn == ghsetup::PlugIn::Missing ? "First, Grasshopper needs the small " AK_APP_NAME " plug-in."
                                                              : "The " AK_APP_NAME " plug-in in Grasshopper is from another version.");
    if (ImGui::Button(plugIn == ghsetup::PlugIn::Missing ? "Add the plug-in to Grasshopper" : "Update the plug-in")) {
      say_ = ghsetup::install();
      plugIn = ghsetup::plugIn();
    }
    ImGui::Dummy({0, 4 * s});
  }
  ImGui::TextUnformatted("Open Rhino and type Grasshopper. It connects by itself.");
  ImGui::PopTextWrapPos();
#if defined(_WIN32)
  if (ImGui::Button("Start Rhino with Grasshopper")) say_ = ghsetup::startRhino();
#endif
}

void GrasshopperPanel::choose(float s) {
  if (auto p = GrasshopperLink::rememberedPath(doc_); !p.empty()) {
    ImGui::PushTextWrapPos();
    ImGui::Text("This model uses %s.", fileName(p).c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Open it again")) link_.open(p);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.c_str());
    ImGui::Separator();
  }
  ImGui::Dummy({0, 2 * s});
  if (ImGui::Button("Open a definition...")) openDialog();
  ImGui::Dummy({0, 4 * s});
  if (link_.documents().empty()) {
    ImGui::TextDisabled("Nothing is open in Grasshopper yet.");
    return;
  }
  ImGui::TextUnformatted("Or use one that is open in Grasshopper:");
  std::string pick;
  for (auto& d : link_.documents()) {
    ImGui::PushID(d.id.c_str());
    if (ImGui::Selectable(d.name.empty() ? "Untitled" : d.name.c_str())) pick = d.id;
    if (ImGui::IsItemHovered() && !d.path.empty()) ImGui::SetTooltip("%s", d.path.c_str());
    ImGui::PopID();
  }
  if (!pick.empty()) {
    say_.clear();
    link_.attach(pick);
  }
}

void GrasshopperPanel::inputs(float s) {
  auto& d = *link_.definition();
  if (d.inputs.empty()) {
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("This definition has no sliders or other inputs that " AK_APP_NAME " can change.");
    ImGui::PopTextWrapPos();
    return;
  }
  // Inputs without a group first, then one heading per Grasshopper group, in canvas order.
  std::vector<std::string> groups{""};
  for (auto& i : d.inputs)
    if (std::find(groups.begin(), groups.end(), i.group) == groups.end()) groups.push_back(i.group);
  std::vector<std::string> ids;
  for (auto& g : groups) {
    bool any = std::any_of(d.inputs.begin(), d.inputs.end(), [&](auto& i) { return i.group == g; });
    if (!any) continue;
    ImGui::SeparatorText(g.empty() ? "Inputs" : g.c_str());
    ImGui::PushID(g.c_str());
    if (ImGui::BeginTable("in", 2, ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.36f);
      ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.64f);
      for (auto& i : d.inputs)
        if (i.group == g) inputRow(*link_.input(i.id), s);
      ImGui::EndTable();
    }
    ImGui::PopID();
  }
  if (!d.other.empty()) {
    std::set<std::string> names(d.other.begin(), d.other.end());
    std::string list;
    for (auto& n : names) list += (list.empty() ? "" : ", ") + n;
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("Only in Grasshopper: %s", list.c_str());
    ImGui::PopTextWrapPos();
  }
}

void GrasshopperPanel::inputRow(GhInput& in, float s) {
  (void)s;
  ImGui::PushID(in.id.c_str());
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(in.name.c_str());
  if (ImGui::IsItemHovered() && ImGui::CalcTextSize(in.name.c_str()).x > ImGui::GetColumnWidth()) ImGui::SetTooltip("%s", in.name.c_str());
  ImGui::TableNextColumn();
  ImGui::SetNextItemWidth(-FLT_MIN);
  switch (in.kind) {
    case GhInput::Kind::Number:
    case GhInput::Kind::Integer: {
      double v = in.value;
      const bool whole = in.kind == GhInput::Kind::Integer;
      std::string fmt = "%." + std::to_string(whole ? 0 : std::min(in.decimals, 6)) + "f";
      if (in.slider) {
        if (ImGui::SliderScalar("##v", ImGuiDataType_Double, &v, &in.min, &in.max, fmt.c_str(), ImGuiSliderFlags_AlwaysClamp))
          link_.setNumber(in.id, v);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Ctrl+click to type a value");
      } else if (ImGui::InputScalar("##v", ImGuiDataType_Double, &v, nullptr, nullptr, whole ? "%.0f" : "%.6g",
                                    ImGuiInputTextFlags_EnterReturnsTrue)) {
        link_.setNumber(in.id, v);
      }
      break;
    }
    case GhInput::Kind::Toggle: {
      bool on = in.on;
      if (ImGui::Checkbox("##v", &on)) link_.setToggle(in.id, on);
      break;
    }
    case GhInput::Kind::Choice: {
      const char* now = in.choice >= 0 && in.choice < int(in.choices.size()) ? in.choices[in.choice].c_str() : "";
      if (ImGui::BeginCombo("##v", now)) {
        int pick = -1;
        for (int k = 0; k < int(in.choices.size()); ++k) {
          ImGui::PushID(k);
          if (ImGui::Selectable(in.choices[k].c_str(), k == in.choice)) pick = k;
          ImGui::PopID();
        }
        ImGui::EndCombo();
        if (pick >= 0) link_.setChoice(in.id, pick);
      }
      break;
    }
    case GhInput::Kind::Text: {
      std::string t = in.text;
      if (ImGui::InputText("##v", &t, ImGuiInputTextFlags_EnterReturnsTrue)) link_.setText(in.id, t);
      break;
    }
    case GhInput::Kind::Geometry: {
      std::string now;
      if (!in.objects.empty()) {
        std::size_t there = 0;
        for (auto id : in.objects) there += doc_.get(id) ? 1 : 0;
        now = counted(there, "object") + " from the model";
      } else {
        now = in.own ? "Its own (" + std::to_string(in.own) + ")" : "Nothing yet";
      }
      if (ImGui::Button("Use selection")) useSelection(in);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Give this input the objects selected in the model. It follows them when they change.");
      if (!in.objects.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) link_.setObjects(doc_, in.id, {});
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Go back to the definition's own geometry");
      }
      ImGui::TextDisabled("%s", now.c_str());
      if (!in.objects.empty() && ImGui::IsItemClicked()) doc_.selectOnly(in.objects);
      break;
    }
  }
  ImGui::PopID();
}

void GrasshopperPanel::results(float s) {
  (void)s;
  auto& d = *link_.definition();
  ImGui::SeparatorText("Result");
  if (d.outputs.empty()) {
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("Nothing is previewed in Grasshopper, so there is nothing to show.");
    ImGui::PopTextWrapPos();
  }
  std::string change;
  bool to = false;
  for (auto& o : d.outputs) {
    ImGui::PushID(o.id.c_str());
    bool shown = o.shown;
    if (ImGui::Checkbox("##show", &shown)) change = o.id, to = shown;
    ImGui::SameLine();
    ImGui::TextUnformatted(o.name.c_str());
    if (ImGui::IsItemHovered() && !o.source.empty()) ImGui::SetTooltip("From %s", o.source.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%d", o.count);
    ImGui::PopID();
  }
  if (!change.empty()) link_.setShown(change, to);
  for (auto& v : link_.values()) {
    if (v.lines.size() == 1) {
      ImGui::TextDisabled("%s:", v.name.c_str());
      ImGui::SameLine();
      ImGui::TextUnformatted(v.lines[0].c_str());
    } else if (ImGui::TreeNode(v.name.c_str(), "%s (%d)", v.name.c_str(), int(v.lines.size()))) {
      for (auto& l : v.lines) ImGui::TextUnformatted(l.c_str());
      ImGui::TreePop();
    }
  }
  ImGui::PushTextWrapPos();
  if (link_.notShown())
    ImGui::TextDisabled("%s cannot be shown in " AK_APP_NAME " yet (meshes).", counted(link_.notShown(), "item").c_str());
  for (auto& n : link_.notes()) {
    ImGui::PushStyleColor(ImGuiCol_Text, n.level == link::GhNote::Level::Error ? kBad : kWait);
    ImGui::Text("%s: %s", n.where.c_str(), n.text.c_str());
    ImGui::PopStyleColor();
  }
  if (link_.lastSolveMs() > 0) ImGui::TextDisabled("Solved in %.0f ms", link_.lastSolveMs());
  ImGui::PopTextWrapPos();
}

}  // namespace ak::app
