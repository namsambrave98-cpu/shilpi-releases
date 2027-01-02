// The Options window, one for all three screens: a list of pages on the left with a box to search them,
// the page on the right. Short names for commands, keys and toolbars are changed here too. Everything
// takes effect at once and is kept.
#include "app.hpp"
#include "chord.hpp"
#include "icon_draw.hpp"
#include "icons3d.hpp"
#include "motion.hpp"
#include "ribbon.hpp"
#include "settings.hpp"

#include <akriti/draft/engine.hpp>
#include <akriti/render/gpu.hpp>

#include <akriti/steel/keys.hpp>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

struct Page {
  const char* group;
  const char* name;
  const char* words;                         // found by the search box too
};
constexpr Page kPages[] = {
    {"Document Properties", "Linetypes and Hatch", "linetype scale print width annotation styles dimensions lines"},
    {"Document Properties", "Notes and User Text", "summary about file"},
    {"Document Properties", "Units", "tolerance millimetre feet inch metre"},
    {AK_APP_NAME " Options", "Advanced", "all settings every filter modified names values"},
    {AK_APP_NAME " Options", "Alerter", "long command sound flash done finished seconds notify"},
    {AK_APP_NAME " Options", "Aliases", "short names commands abbreviations import export"},
    {AK_APP_NAME " Options", "Appearance", "theme dark light colour color background grid axis selected locked layer crosshair icons size interface tabs panels menus"},
    {AK_APP_NAME " Options", "Display Modes", "wireframe shaded rendered ghosted background gradient edges isocurves width point size transparency naked open smooth tangent seams mesh wires outline silhouette smoothness"},
    {AK_APP_NAME " Options", "Drafting Screen", "2d crosshair pickbox grips snap reach right click wheel"},
    {AK_APP_NAME " Options", "Files", "autosave template export import backup defaults texture picture folders search paths"},
    {AK_APP_NAME " Options", "General", "startup commands repeat isocurves density options window updates privacy"},
    {AK_APP_NAME " Options", "Keyboard", "shortcuts keys ctrl function"},
    {"Modeling Aids", "Snaps", "osnap object snaps ortho planar grid snap elevator tab construction plane universal apparent intersection"},
    {"Modeling Aids", "Nudge", "arrows move step alt uvn control polygon"},
    {"Modeling Aids", "SmartTrack and Guides", "tracking lines smart point guide ortho tangent perpendicular"},
    {"Modeling Aids", "Cursor ToolTips", "tooltip distance point angle prompt beside cursor"},
    {"Modeling Aids", "Gumball", "widget handles arrows arcs scale plane size colour snapping"},
    {"More", "Mouse", "drag window crossing middle button wheel right hold context copy alt pick click filter pen touch threshold"},
    {"More", "Rendering", "raytraced render settings sun ground"},
    {"More", "Selection Menu", "which one pick list overlapping objects highlight"},
    {"More", "Toolbars", "buttons icons tabs customise customize move lock containers"},
    {"More", "View", "pan zoom rotate named views viewport linked lens maximize linetypes camera border graphics direct3d directx vulkan opengl driver flicker"},
};

// Short names that people coming from Rhino have in their fingers.
const std::map<std::string, std::string>& usualNames() {
  static const std::map<std::string, std::string> m = {
      {"c", "SelCrossing"}, {"coff", "CurvatureGraphOff"}, {"con", "CurvatureGraph"}, {"m", "Move"}, {"o", "Ortho"}, {"p", "Planar"},
      {"poff", "PointsOff"}, {"pon", "PointsOn"}, {"s", "Snap"}, {"u", "Undo"}, {"w", "SelWindow"}, {"z", "Zoom"},
      {"ze", "Zoom Extents"}, {"zea", "Zoom All"}, {"zs", "Zoom Selected"}, {"zw", "Zoom Window"}, {"break", "SubCrv"}, {"selpolysurface", "SelPolysrf"},
  };
  return m;
}

}  // namespace

// Told to the icons in every frame; it costs nothing while nothing changes.
void App::iconLook() const {
  const ImU32 c = iconAccent();
  const std::uint32_t rgb = (c & 255) << 16 | (c & 0xFF00) | ((c >> 16) & 255);
  art::setLook(art::Style(iconStyle_), iconInk_ ? rgb : 0);
  motion::enable(motion_);
  draft_->named(named_);
  draft_->ground(lookSolid(look(), false));
}

ImU32 App::iconAccent() const {
  if (iconInk_ == 1) return lightTheme_ ? IM_COL32(214, 96, 10, 255) : IM_COL32(245, 150, 60, 255);
  if (iconInk_ == 2) return lightTheme_ ? IM_COL32(120, 124, 130, 255) : IM_COL32(170, 174, 180, 255);
  return lightTheme_ ? IM_COL32(20, 116, 200, 255) : IM_COL32(96, 178, 250, 255);
}

// ---- short names and macros --------------------------------------------------------------------------------

std::optional<std::pair<std::string, std::string>> App::aliasFor(const std::string& typed) const {
  const std::string t = lower(typed);
  if (auto i = aliases_.find(t); i != aliases_.end()) {
    if (i->second.empty()) return std::nullopt;
    return *i;
  }
  if (persona_ == Persona::Model && (t == "o" || t == "c")) return *usualNames().find(t);   // Rhino's Ortho and SelCrossing, as the Aliases page says
  if (CommandRegistry::instance().find(t) || findAppCommand(t)) return std::nullopt;   // a command of that name comes first
  if (auto i = usualNames().find(t); i != usualNames().end()) return *i;
  return std::nullopt;
}

// A line as people write macros for Rhino: "! _Line" or "'_Zoom _Extents"; or the name of one of the macros.
void App::runMacro(const std::string& text) {
  for (auto& [name, lines] : macros_)
    if (lower(name) == lower(text)) return runLines(lines);
  if (text.find('\n') != std::string::npos) return runLines(text);
  if (text.find("; ") != std::string::npos) {
    // Several steps. The last one asks for what it needs, as if typed.
    std::string all = text;
    for (std::size_t i; (i = all.find("; ")) != std::string::npos;) all.erase(i + 1, 1);
    const std::string last = lower(all.substr(all.rfind(';') + 1));
    if (last != "enter" && last != "pause" && last != "multipause" && knownCommand(last.substr(0, last.find(' ')))) all += " Pause";
    if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
    asking_.reset(), waiting_.reset();
    return runCommands(all, true);
  }
  std::istringstream in(text);
  std::string line, w;
  while (in >> w) {
    while (!w.empty() && (w[0] == '!' || w[0] == '\'')) w.erase(0, 1);
    if (w.size() > 1 && w[0] == '-' && std::isalpha((unsigned char)w[w[1] == '_' ? 2 : 1])) w.erase(0, 1);
    if (w.size() > 1 && w[0] == '_') w.erase(0, 1);
    if (!w.empty()) line += (line.empty() ? "" : " ") + w;
  }
  if (!line.empty()) runShortcut(line);
}

// ---- the window ----------------------------------------------------------------------------------------------

// The page that a name of Rhino's means ("ModelingAids", "PlugIns"); "" when there is none like it.
std::string App::optionsPageFor(const std::string& word) {
  if (word == "modelingaids" || word == "osnap") return "Snaps";
  if (word == "colors" || word == "colours") return "Appearance";
  std::string best;
  for (auto& p : kPages) {
    std::string n;
    for (char c : lower(p.name)) if (std::isalpha((unsigned char)c)) n += c;
    if (n == word || n.rfind(word, 0) == 0 || word.rfind(n, 0) == 0) return p.name;
    std::istringstream words(p.words);
    for (std::string w; words >> w;) if (best.empty() && w == word) best = p.name;
  }
  return best;
}

void App::optionsAt(const std::string& page) {
  if (!page.empty()) optionsPage_ = page == "Modeling Aids" ? "Snaps" : page == "Mouse and Selection" ? "Mouse" : page;
  else if (!showOptions_ && persona_ == Persona::Draft) optionsPage_ = "Drafting Screen";
  showOptions_ = true;
  optionsFind_.clear();
}

// A box for a command that offers the names that match.
void App::commandField(const char* id, std::string& text, float width) {
  ImGui::SetNextItemWidth(width);
  ImGui::InputTextWithHint(id, "Command, as you would type it", &text);
  const bool active = ImGui::IsItemActive();
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  const std::string popup = std::string("##names") + id;
  auto* box = ImGui::GetStateStorage();
  const ImGuiID key = ImGui::GetID(popup.c_str());
  bool open = box->GetBool(key);
  if (active) open = !text.empty() && text.find(' ') == std::string::npos;
  if (!open) return void(box->SetBool(key, false));
  auto names = completeCommand(text);
  if (names.empty() || lower(names[0]) == lower(text)) return void(box->SetBool(key, false));
  const int n = std::min(int(names.size()), 8);
  ImGui::SetNextWindowPos({a.x, b.y + 1});
  ImGui::SetNextWindowSize({b.x - a.x, float(n) * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y * 2});
  bool hovered = false;
  if (ImGui::Begin(popup.c_str(), nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    hovered = ImGui::IsWindowHovered();
    for (int i = 0; i < n; ++i)
      if (ImGui::Selectable(names[std::size_t(i)].c_str(), false, ImGuiSelectableFlags(ImGuiSelectableFlags_SelectOnClick))) text = names[std::size_t(i)], hovered = false;
  }
  ImGui::End();
  box->SetBool(key, active || hovered);
}

void App::optionsWindow() {
  barsPage_ = false;
  takingKey_ = takingKey_ && showOptions_ && optionsPage_ == "Keyboard";
  if (!showOptions_) return optionsShown_.clear();
  if (optionsShown_ != optionsPage_) optionsShown_ = optionsPage_, optionsDraft_ = persona_ == Persona::Draft;   // the keys of the screen one comes from
  const float k = ImGui::GetFontSize() / 13.0f;
  const ImVec2 mid = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos({mid.x, mid.y + 60 * k}, ImGuiCond_Appearing, {0.5f, 0.5f});   // the toolbars stay in sight
  const ImVec2 room = ImGui::GetMainViewport()->WorkSize;
  ImGui::SetNextWindowSize({std::min(820 * k, room.x * 0.9f), std::min(560 * k, room.y * 0.8f)}, ImGuiCond_Appearing);
  if (ImGui::Begin("Options", &showOptions_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    optionsBox_ = {wp.x, wp.y, wp.x + ws.x, wp.y + ws.y};
    if (!takingKey_ && session_.status() != CommandSession::Status::Collecting && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) &&
        !(ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::IsAnyItemActive()) && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
      showOptions_ = false;
    ImGui::BeginChild("pages", {185 * k, 0}, ImGuiChildFlags_Borders);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Find a setting", &optionsFind_);
    const std::string f = lower(optionsFind_);
    std::string group;
    const char* only = nullptr;
    for (auto& p : kPages) {
      if (!f.empty() && lower(p.name).find(f) == std::string::npos && lower(p.words).find(f) == std::string::npos) continue;
      if (group != p.group) group = p.group, ImGui::Spacing(), ImGui::TextDisabled("%s", p.group);
      if (!only) only = p.name;
      ImGui::Indent(8 * k);
      if (ImGui::Selectable(p.name, optionsPage_ == p.name)) optionsPage_ = p.name;
      ImGui::Unindent(8 * k);
    }
    if (!f.empty() && only && ImGui::IsKeyPressed(ImGuiKey_Enter)) optionsPage_ = only;
    if (group.empty()) ImGui::TextWrapped("Nothing by that name.");
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("page");
    ImGui::PushItemWidth(150 * k);
    bool changed = false;
    auto number = [&](const char* label, double& value, double lo, double hi) {
      double x = value;
      if (ImGui::InputDouble(label, &x, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue) || (ImGui::IsItemDeactivatedAfterEdit() && x != value)) {
        if (x >= lo && x <= hi) value = x, changed = true;
      }
    };
    auto note = [&](const char* text) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s", text);
      ImGui::PopStyleColor();
    };
    const std::string page = optionsPage_;
    ImGui::SeparatorText(page.c_str());
    if (page == "Units" || page == "Linetypes and Hatch") {
      auto state = [&](const char* label, const char* undo, double Document::State::*field, double lo, double hi) {
        double x = doc_.state().*field;
        const double was = x;
        number(label, x, lo, hi);
        if (x != was) doc_.editState(undo, [&](Document::State& s) { s.*field = x; });
      };
      if (page == "Units") {
        const LengthUnit all[] = {LengthUnit::Millimetre, LengthUnit::Centimetre, LengthUnit::Metre, LengthUnit::Inch, LengthUnit::Foot};
        if (ImGui::BeginCombo("Units of the file", unitName(doc_.state().units))) {
          for (auto u : all)
            if (ImGui::Selectable(unitName(u), u == doc_.state().units) && u != doc_.state().units) askUnits(u);
          ImGui::EndCombo();
        }
        state("Absolute tolerance", "Tolerance", &Document::State::absoluteTolerance, 1e-6, 10);
        ImGui::Spacing();
        if (ImGui::Button("How the 2D drawing shows lengths...")) setPersona(Persona::Draft), draft_->run("UNITS");
      } else {
        state("Linetype scale", "Linetype scale", &Document::State::linetypeScale, 1e-6, 1e6);
        state("Hatch scale", "Hatch scale", &Document::State::hatchScale, 1e-6, 1e6);
        state("Default print width (mm)", "Print width", &Document::State::defaultPrintWidth, 0.01, 10);
        ImGui::Spacing();
        if (ImGui::Button("Annotation styles...")) showStyles_ = true;
      }
      changed = false;
    } else if (page == "Notes and User Text") {
      ImGui::TextWrapped("%s", doc_.summary().c_str());
      ImGui::Spacing();
      if (ImGui::Button("Notes...")) showNotes_ = true;
      ImGui::SameLine();
      if (ImGui::Button("User text...")) showDocText_ = true;
    } else if (page == "Appearance") {
      int dark = !lightTheme_;
      ImGui::TextUnformatted("3D and BIM screens");
      ImGui::SameLine(170 * k);
      if (ImGui::RadioButton("Light", &dark, 0) || (ImGui::SameLine(), ImGui::RadioButton("Dark", &dark, 1))) lightTheme_ = !dark, applyTheme(persona_ != Persona::Draft && lightTheme_), changed = true;
      ImGui::TextUnformatted("Look of the panels");
      ImGui::SameLine(170 * k);
      for (int i = 0; i < kLooks; ++i) {
        if (i) ImGui::SameLine();
        changed |= ImGui::RadioButton(lookName(Look(i)), &look_, i);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", lookTip(Look(i)));
      }
      ImGui::TextUnformatted("Movement");
      ImGui::SameLine(170 * k);
      changed |= ImGui::Checkbox("Icons grow under the mouse, tabs and screens glide", &motion_);
      ImGui::TextUnformatted("Second colour of the icons");
      ImGui::SameLine(170 * k);
      for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        static const char* names[] = {"Blue", "Orange", "Grey"};
        changed |= ImGui::RadioButton(names[i], &iconInk_, i);
      }
      // Every style with the same few tools, on the ground they will stand on.
      ImGui::Spacing();
      ImGui::TextUnformatted("Style of the icons");
      const float cell = 30 * k, pad = 8 * k, high = cell + ImGui::GetTextLineHeight() + 3 * pad;
      const float across = std::floor((ImGui::GetContentRegionAvail().x - pad) / 2);
      for (int i = 0; i < art::kStyles; ++i) {
        if (i % 2) ImGui::SameLine(0, pad);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool on = iconStyle_ == i;
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("style", {across, high})) iconStyle_ = i, changed = true;
        const bool hot = ImGui::IsItemHovered();
        ImGui::PopID();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(at, {at.x + across, at.y + high}, ImGui::GetColorU32(hot ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), 6 * k);
        dl->AddRect(at, {at.x + across, at.y + high}, on ? IM_COL32(217, 115, 26, 255) : ImGui::GetColorU32(ImGuiCol_Border), 6 * k, 0, (on ? 2.f : 1.f) * k);
        float x = at.x + pad;
        for (const char* n : {"Loft", "Box", "BooleanDifference", "Trim", "Circle", "Move", "Dim", "Layer"}) {
          if (x + cell * 0.8f > at.x + across - pad / 2) break;
          drawIcon3dIn(dl, art::Style(i), n, {x, at.y + pad}, 24 * k, ImGui::GetColorU32(ImGuiCol_Text));
          x += cell;
        }
        dl->AddText({at.x + pad, at.y + 2 * pad + cell * 0.85f}, ImGui::GetColorU32(ImGuiCol_Text), art::styleName(art::Style(i)));
        if (hot && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", art::styleTip(art::Style(i)));
      }
      note("The same style is used on the 3D, BIM and drafting screens.");
      ImGui::Spacing();
      if (int size = int(uiSize_); ImGui::SliderInt("Size of everything (%)", &size, 70, 200)) uiSize_ = size;
      changed |= ImGui::IsItemDeactivatedAfterEdit();
      note("The size changes the next time " AK_APP_NAME " opens. The toolbars have a size of their own under Toolbars.");
      ImGui::SeparatorText("Toolbars");
      if (ImGui::RadioButton("Ribbon with the tools' names", named_) && !named_) namedLayout(true);
      if (ImGui::RadioButton("Classic toolbars, pictures alone", !named_) && named_) namedLayout(false);
      ImGui::SeparatorText("Show");
      changed |= ImGui::Checkbox("Menus", &menus_);
      changed |= ImGui::Checkbox("Tools on the left", &leftBar_);
      changed |= ImGui::Checkbox("Panels on the right", &rightBar_);
      changed |= ImGui::Checkbox("Object snap bar", &snapBar_);
      changed |= ImGui::Checkbox("Viewport tabs", &viewTabs_);
      double rows = historyRows();
      number("Lines of history above the command box", rows, 0, 20);
      if (std::round(rows) != historyRows()) cmdRows_ = std::round(rows);
      changed |= prefPage(page, k);
    } else if (page == "View") {
      ImGui::SeparatorText("Graphics");
      if (graphicsKey_.empty()) graphicsKey_ = loadGraphicsKey();
      const render::Graphics kept = render::graphicsFromKey(graphicsKey_);
      static constexpr render::Graphics kChoices[] = {render::Graphics::Automatic,
#if defined(_WIN32)
                                                      render::Graphics::Direct3D12,
#endif
#if !defined(__APPLE__)
                                                      render::Graphics::Vulkan, render::Graphics::OpenGL,
#endif
      };
      for (const auto g : kChoices)
        if (ImGui::RadioButton(render::graphicsName(g), kept == g)) graphicsKey_ = render::graphicsKey(g), saveGraphicsKey(graphicsKey_);
      note(("Takes effect the next time " AK_APP_NAME " opens. Running now: " + gpu_.info().adapter + " (" + gpu_.info().backend + "). If one cannot start, another is used.").c_str());
#if defined(_WIN32)
      note("Try another if the window flickers or shows stray bars. Automatic uses Vulkan on GeForce RTX 50 cards, and Direct3D 12 on others.");
#endif
      if (std::getenv("AKRITI_GRAPHICS")) note("AKRITI_GRAPHICS is set on this computer and goes before this choice.");
      ImGui::SeparatorText("On screen");
      changed |= ImGui::Checkbox("Crosshair across the view", &crosshair_);
      changed |= ImGui::Checkbox("Show linetypes", &linetypeDisplay_);
      changed |= ImGui::Checkbox("Shaded background", &gradient_);
      changed |= ImGui::Checkbox("Status bar shows world coordinates", &worldCoords_);
      number("Zoom Extents border", render::Camera::extentsBorder, 0.5, 5);
      note("1.1 leaves a tenth free round the model.");
      changed |= prefPage(page, k);
    } else if (page == "Display Modes") {
      displayModePage(k);
    } else if (page == "Advanced") {
      advancedPage(k);
    } else if (page == "Alerter") {
      note("Commands that keep the window busy for a while can tell you when they are done.");
      changed |= prefPage(page, k);
    } else if (page == "General") {
      changed |= prefPage(page, k);
      ImGui::SeparatorText("Updates");
      if (ImGui::Button("Check for updates now...")) updates_.open();
      ImGui::SeparatorText("Privacy");
      note(AK_APP_NAME " sends no usage statistics. It goes online only to look for updates, and for the AI tab when you use it.");
    } else if (page == "Rendering") {
      note("How Rendered views and pictures are made is set in the Rendering panel.");
      if (ImGui::Button("Open render settings...")) runCommandLine("RenderSettings");
    } else if (page == "Selection Menu") {
      changed |= ImGui::Checkbox("Ask which one when objects lie over each other", &choiceList_);
      changed |= prefPage(page, k);
    } else if (page == "Mouse") {
      ImGui::TextUnformatted("A drag that starts on an object that is not picked");
      int only2 = dragSelectedOnly_;
      changed |= ImGui::RadioButton("moves it, as in Rhino", &only2, 0);
      changed |= ImGui::RadioButton("draws a selection box; only picked objects move", &only2, 1);
      dragSelectedOnly_ = only2;
      note("Left to right picks what is wholly inside, right to left what the box touches. Alt before the press always draws a box. Alt while dragging makes a copy.");
      ImGui::Spacing();
      changed |= ImGui::Checkbox("Dragging always makes a copy", &dragCopies_);
      number("Strength of a drag (%)", dragStrength_, 1, 100);
      changed |= prefPage(page, k);
      ImGui::SeparatorText("What can be picked");
      if (ImGui::Checkbox("Use the selection filter", &selFilter_.on)) applyFilterChange();
      note("The filter's own boxes are in the bar at the bottom, under Filter.");
      ImGui::SeparatorText("Pen and fingers");
      note("A pen works like the mouse; its side button is the right button. One finger picks and drags, two slide and zoom, three turn the view, and a long press is the right button.");
    } else if (page == "Snaps") {
      changed |= ImGui::Checkbox("Object snaps", &snaps_.osnap);
      if (ImGui::BeginTable("snaps", 3)) {
        for (auto& n : snapNames()) {
          ImGui::TableNextColumn();
          changed |= ImGui::Checkbox(n.label, &(snaps_.*(n.flag)));
        }
        ImGui::EndTable();
      }
      changed |= ImGui::Checkbox("Snap to meshes", &snaps_.meshes);
      changed |= ImGui::Checkbox("Project snaps onto the construction plane", &snaps_.project);
      changed |= ImGui::Checkbox("Snap to locked objects", &snapLocked_);
      changed |= ImGui::Checkbox("Snap to points behind surfaces", &snapOccluded_);
      number("Reach of snaps (pixels)", snaps_.radiusPx, 2, 100);
      ImGui::SeparatorText("Grid snap and ortho");
      changed |= ImGui::Checkbox("Ortho", &snaps_.ortho);
      number("Ortho angle (degrees)", snaps_.orthoAngle, 1, 180);
      changed |= ImGui::Checkbox("Ortho holds upwards too", &orthoUp_);
      changed |= ImGui::Checkbox("Planar", &snaps_.planar);
      changed |= ImGui::Checkbox("Grid snap", &snaps_.grid);
      number("Grid snap spacing (mm)", snaps_.gridStep, 1e-6, 1e6);
      note("While a point is asked for: Shift turns Ortho the other way, Tab locks the direction, Ctrl+click starts the elevator, a tap of Ctrl remembers a point for SmartTrack (two taps forget all), Alt turns object snaps the other way.");
      changed |= prefPage(page, k);
    } else if (page == "SmartTrack and Guides") {
      changed |= trackingOptions();
      changed |= ImGui::Checkbox("Crosshair across the view", &crosshair_);
      changed |= prefPage(page, k);
    } else if (page == "Cursor ToolTips") {
      changed |= prefPage(page, k);
    } else if (page == "Nudge") {
      changed |= prefPage(page, k);
      ImGui::SeparatorText("Steps (in the file's units)");
      number("on their own", nudgeStep_[0], 1e-6, 1e6);
      number("with Ctrl", nudgeStep_[1], 1e-6, 1e6);
      number("with Shift", nudgeStep_[2], 1e-6, 1e6);
    } else if (page == "Gumball") {
      changed |= ImGui::Checkbox("Gumball", &gumballOn_);
      changed |= gumballOptions();
      changed |= ImGui::Checkbox("It goes back to the middle for a new selection", &gumballReset_);
      changed |= ImGui::Checkbox("Scale handles reach the edge of the object (GumballScaleMode Absolute)", &gumballSizes_);
      ImGui::TextUnformatted("Dragged objects stay level with");
      static const char* level[] = {"the construction plane", "the world XY plane", "the screen"};
      ImGui::SetNextItemWidth(200 * k);
      if (ImGui::Combo("##level", &dragMode_, level, 3)) changed = true;
      changed |= prefPage(page, k);
    } else if (page == "Keyboard") {
      keysPage(k);
    } else if (page == "Aliases") {
      aliasesPage(k);
    } else if (page == "Toolbars") {
      barsPage_ = persona_ != Persona::Draft;
      toolbarsPage(k);
    } else if (page == "Drafting Screen") {
      draft_->settings();
    } else if (page == "Files") {
      number("Keep unsaved work every (minutes)", autosaveMinutes_, 0, 1000);
      note("0 turns it off. If " AK_APP_NAME " closes by accident, Autosave Recover opens the copy.");
      if (ImGui::Button("New files start as this one")) moreCommand("SaveAsTemplate");
      std::error_code ec;
      fs::path t = settingsFolder() / "templates" / "Default.ish";
      if (!fs::exists(t, ec)) t.replace_extension(".akr");
      if (fs::exists(t, ec)) {
        ImGui::SameLine();
        if (ImGui::Button("Start empty again")) fs::remove(t, ec);
      }
      ImGui::SeparatorText("Your options");
      if (ImGui::Button("Export options...")) moreCommand("OptionsExport");
      ImGui::SameLine();
      if (ImGui::Button("Import options...")) moreCommand("OptionsImport");
      ImGui::Spacing();
      if (ImGui::Button("Put all options back as they were")) ImGui::OpenPopup("sure");
      if (ImGui::BeginPopup("sure")) {
        ImGui::TextUnformatted("Your keys, short names and toolbars stay as they are.");
        if (ImGui::Button("Put them back")) moreCommand("Reset Yes"), lastCommand("Reset Yes"), applyTheme(persona_ != Persona::Draft && lightTheme_), ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
      }
      changed |= prefPage(page, k);
    }
    if (changed) savePrefs(), prefsChanged();
    ImGui::PopItemWidth();
    ImGui::EndChild();
  }
  ImGui::End();
}

// ---- keys ------------------------------------------------------------------------------------------------------

void App::keysPage(float k) {
  int& screen = optionsDraft_;
  ImGui::RadioButton("3D and BIM", &screen, 0);
  ImGui::SameLine();
  ImGui::RadioButton("Drafting", &screen, 1);
  ImGui::SameLine();
  ImGui::RadioButton("Structural", &screen, 2);
  if (screen == 2) {
    // The keys Tekla users know. A key set on the 3D page stays the person's own here too.
    int letters = prefs_.steelLetters;
    ImGui::SetNextItemWidth(220 * k);
    if (ImGui::Combo("In Structural, letters are", &letters, "Tekla shortcuts\0Typed commands\0")) prefs_.steelLetters = letters, savePrefs();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##steelkeyfind", "Find a key or what it does", &keyFind_);
    const std::string f = lower(keyFind_);
    if (ImGui::BeginTable("steelkeys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY)) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthStretch, 0.25f);
      ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch, 0.75f);
      ImGui::TableHeadersRow();
      for (const steel::Key& key : steel::keys()) {
        const std::string what = std::string(key.about) + (key.command[0] ? "" : " (not there yet)");
        if (!f.empty() && lower(key.chord + std::string(" ") + what).find(f) == std::string::npos) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(key.chord);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(what.c_str());
      }
      ImGui::EndTable();
    }
    return;
  }
  auto& own = screen ? draft_->ownKeys() : keyOverrides_;
  std::vector<Shortcut> all;
  if (screen) {
    all = DraftUi::usualKeys();
    for (auto& [chord, command] : own) {
      auto i = std::find_if(all.begin(), all.end(), [&](auto& s) { return lower(s.chord) == lower(chord); });
      if (i == all.end()) all.push_back({chord, command, ""});
      else i->command = command, i->about = "";
    }
  } else all = shortcuts();
  auto keep = [&] { screen ? draft_->keepSettings() : (shortcuts_.clear(), savePrefs()); };

  // Press the keys, then say what they do.
  if (takingKey_) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) takingKey_ = false;
    else if (std::string c = chordNow(); !c.empty()) {
      keyNew_ = c, takingKey_ = false;
      for (auto& s : all) if (lower(s.chord) == lower(c)) keyCommand_ = s.command;
    }
  }
  if (ImGui::Button(takingKey_ ? "Press the keys now" : keyNew_.empty() ? "Set a key..." : (keyNew_ + "##take").c_str(), {150 * k, 0})) takingKey_ = !takingKey_;
  ImGui::SameLine();
  commandField("##keycommand", keyCommand_, 260 * k);
  ImGui::SameLine();
  const Chord c = parseChord(keyNew_);
  // A letter or digit alone is typing.
  const bool alone = !c.ctrl && !c.alt && ((c.key >= ImGuiKey_A && c.key <= ImGuiKey_Z) || (c.key >= ImGuiKey_0 && c.key <= ImGuiKey_9) || (c.key >= ImGuiKey_Apostrophe && c.key <= ImGuiKey_GraveAccent));
  ImGui::BeginDisabled(c.key == ImGuiKey_None || alone);
  if (ImGui::Button("Keep")) {
    std::erase_if(own, [&](auto& e) { return lower(e.first) == lower(keyNew_); });
    own[keyNew_] = keyCommand_;
    keep();
    keyNew_.clear(), keyCommand_.clear();
  }
  ImGui::EndDisabled();
  if (alone && c.key != ImGuiKey_None) ImGui::TextUnformatted("Letters and digits need Ctrl or Alt with them, since on their own they are typing.");
  else ImGui::TextDisabled("With no command the keys do nothing.");
  ImGui::SetNextItemWidth(-90 * k);
  ImGui::InputTextWithHint("##keyfind", "Find a key or a command", &keyFind_);
  ImGui::SameLine();
  if (ImGui::Button("As it was", {-1, 0})) ImGui::OpenPopup("keys back");
  if (ImGui::BeginPopup("keys back")) {
    if (ImGui::Button("Put every key back")) own.clear(), keep(), ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  const std::string f = lower(keyFind_);
  if (!screen && ImGui::Button("From Rhino...")) importRhino("");
  if (!screen && ImGui::IsItemHovered()) ImGui::SetTooltip("Bring in your keyboard shortcuts and aliases from Rhino");
  if (ImGui::BeginTable("keys", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthStretch, 0.22f);
    ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch, 0.34f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 0.36f);
    ImGui::TableSetupColumn("##x", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 0.08f);
    ImGui::TableHeadersRow();
    if (auto* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount > 0) {
      const int column = sort->Specs[0].ColumnIndex;
      const bool down = sort->Specs[0].SortDirection == ImGuiSortDirection_Descending;
      std::stable_sort(all.begin(), all.end(), [&](const Shortcut& a, const Shortcut& b) {
        const std::string x = lower(column ? a.command : a.chord), y = lower(column ? b.command : b.chord);
        return down ? y < x : x < y;
      });
    }
    std::string back;
    for (auto& s : all) {
      if (!f.empty() && lower(s.chord + " " + s.command + " " + s.about).find(f) == std::string::npos) continue;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (ImGui::Selectable(s.chord.c_str(), keyNew_ == s.chord, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) keyNew_ = s.chord, keyCommand_ = s.command;
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(s.command.empty() ? "(nothing)" : s.command.c_str());
      ImGui::TableNextColumn();
      ImGui::TextDisabled("%s", s.about.c_str());
      ImGui::TableNextColumn();
      const auto mine = std::find_if(own.begin(), own.end(), [&](auto& e) { return lower(e.first) == lower(s.chord); });
      if (mine != own.end()) {
        ImGui::PushID(s.chord.c_str());
        if (ImGui::SmallButton("x")) back = mine->first;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Yours. Take it back.");
        ImGui::PopID();
      }
    }
    ImGui::EndTable();
    if (!back.empty()) own.erase(back), keep();
  }
}

// ---- short names -------------------------------------------------------------------------------------------------

void App::aliasesPage(float k) {
  int& screen = optionsDraft_;
  if (screen == 2) screen = 0;   // Structural has no short names of its own
  ImGui::RadioButton("3D and BIM", &screen, 0);
  ImGui::SameLine();
  ImGui::RadioButton("Drafting", &screen, 1);
  ImGui::SetNextItemWidth(90 * k);
  ImGui::InputTextWithHint("##alias", "Short name", &aliasNew_);
  ImGui::SameLine();
  auto& drafting = draft::Commands::instance();
  if (screen) {
    ImGui::SetNextItemWidth(260 * k);
    ImGui::InputTextWithHint("##aliascommand2", "Command, such as POLYLINE", &aliasCommand_);
  } else commandField("##aliascommand", aliasCommand_, 260 * k);
  ImGui::SameLine();
  const bool fine = !aliasNew_.empty() && aliasNew_.find_first_of(" =\n") == std::string::npos && !aliasCommand_.empty();
  ImGui::BeginDisabled(!fine);
  static std::string wrong;
  if (ImGui::Button("Keep")) {
    wrong.clear();
    if (screen) {
      auto* c = drafting.find(aliasCommand_);
      if (c && drafting.alias(aliasNew_, c->name)) draft_->keepSettings(), aliasNew_.clear(), aliasCommand_.clear();
      else wrong = "There is no drafting command called " + aliasCommand_ + ".";
    } else aliases_[lower(aliasNew_)] = aliasCommand_, savePrefs(), aliasNew_.clear(), aliasCommand_.clear();
  }
  ImGui::EndDisabled();
  if (!wrong.empty()) ImGui::TextUnformatted(wrong.c_str());
  else ImGui::TextDisabled(screen ? "Type the short name in the drawing and Enter runs the command." : "The command may have its options with it: Zoom Extents. The name of a macro works too.");
  if (!screen && ImGui::Button("From Rhino...")) importRhino("");
  if (!screen && ImGui::IsItemHovered()) ImGui::SetTooltip("Bring in your keyboard shortcuts and aliases from Rhino");
  if (!screen) ImGui::SameLine(), aliasButtons();
  if (!ImGui::BeginTable("aliases", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY)) return;
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("Short name", ImGuiTableColumnFlags_WidthStretch, 0.25f);
  ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch, 0.6f);
  ImGui::TableSetupColumn("##x", ImGuiTableColumnFlags_WidthStretch, 0.15f);
  ImGui::TableHeadersRow();
  std::string drop;
  auto row = [&](const std::string& name, const std::string& command, bool own) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (ImGui::Selectable(name.c_str(), aliasNew_ == name, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) aliasNew_ = name, aliasCommand_ = command;
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(command.empty() ? "(off)" : command.c_str());
    ImGui::TableNextColumn();
    ImGui::PushID(name.c_str());
    if ((own || !screen) && ImGui::SmallButton(command.empty() ? "Put back" : "x")) drop = name;
    ImGui::PopID();
  };
  if (screen) {
    for (auto& [n, c] : drafting.own) row(n, c, true);
    for (auto& c : drafting.all())
      for (auto& a : c.aliases) if (!drafting.own.count(lower(a))) row(lower(a), c.name, false);
    if (!drop.empty()) drafting.alias(drop, ""), draft_->keepSettings();
  } else {
    std::map<std::string, std::string> all = usualNames();
    for (auto& [n, c] : aliases_) all[n] = c;
    for (auto& [n, c] : all) row(n, c, aliases_.count(n) > 0);
    if (!drop.empty()) {
      // The usual ones are switched off, one's own is gone.
      const auto i = aliases_.find(drop);
      if (i != aliases_.end()) aliases_.erase(i);
      else aliases_[drop] = "";
      savePrefs();
    }
  }
  ImGui::EndTable();
}

// ---- toolbars -----------------------------------------------------------------------------------------------------

void App::toolbarsPage(float k) {
  if (persona_ == Persona::Draft) {
    ImGui::TextWrapped("The toolbars belong to the 3D and BIM screens. The drafting screen has its ribbon at the top.");
    if (ImGui::Button("Go to the 3D screen")) setPersona(Persona::Model);
    return;
  }
  auto& l = bars();
  if (!l.find(editBar_)) editBar_ = l.bars[0].name, editTool_ = -1;
  // The toolbars, ticked when they show.
  ImGui::BeginChild("bars", {170 * k, 0}, ImGuiChildFlags_Borders);
  if (ImGui::Button("New", {-1, 0})) editBar_ = l.add("My tools").name, editTool_ = -1, l.place({editBar_}, Edge::Float, {95, 210}), barsMoved_ = true;
  std::vector<Toolbar> all = l.bars;
  // The sets of the left side go last, under a line of their own.
  const auto sets = std::stable_partition(all.begin(), all.end(), [](const Toolbar& b) { return !isSideSet(b.name); }) - all.begin();
  for (auto& b : all) {
    if (sets < std::ptrdiff_t(all.size()) && &b == &all[std::size_t(sets)]) ImGui::SeparatorText("Left side");
    ImGui::PushID(b.name.c_str());
    bool on = l.shown(b.name);
    if (ImGui::Checkbox("##on", &on)) on ? l.open(b.name) : l.hide(b.name);
    ImGui::SameLine();
    if (ImGui::Selectable(b.name.c_str(), editBar_ == b.name)) editBar_ = b.name, editTool_ = -1, l.shown(b.name) ? l.open(b.name) : void();
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("one");
  Toolbar* bar = l.find(editBar_);
  const bool standard = !standardPlace(bar->name).empty();
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("Drag buttons to move them, here or on the toolbars themselves. Drag one off to take it away, or a command from the list below to add it. Drag a toolbar by its tab to dock it at any side or let it float.");
  ImGui::PopStyleColor();
  ImGui::Checkbox("The left side follows the picked tab", &l.follow);
  ImGui::Checkbox("Lock toolbars, so that nothing is dragged by accident", &l.locked);
  if (const std::string tab = tabOf(bar->name, l.named); !tab.empty()) ImGui::TextDisabled("Shows on the left while the %s tab is picked.", tab.c_str());
  if (!standard) {
    static std::string name, of;
    if (of != bar->name) of = name = bar->name;
    ImGui::SetNextItemWidth(170 * k);
    if (ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit())
      if (l.rename(bar->name, name)) editBar_ = of = name, bar = l.find(editBar_);
    ImGui::SameLine();
  }
  bool gone = false;
  if (!standard && ImGui::Button("Delete this toolbar")) l.remove(std::string(bar->name)), gone = true;
  if (standard && bar->own && ImGui::Button("Put its buttons back")) l.remove(std::string(bar->name)), editTool_ = -1;
  if (gone) {
    editBar_.clear(), editTool_ = -1;
    ImGui::EndChild();
    return;
  }
  // Its buttons.
  const float b = 32 * uiPx(), wide = ImGui::GetContentRegionAvail().x;
  float x = 0;
  int rows = 1;
  for (auto& t : bar->tools) {
    const float w = t.gap() ? 9 * uiPx() : b;
    if (x + w > wide - 14 * k) ++rows, x = 0;
    x += w;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * k, 4 * k});
  ImGui::BeginChild("buttons", {0, float(std::min(rows, 3)) * b + 10 * k}, ImGuiChildFlags_Borders);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  barButtons(editBar_, {ImGui::GetContentRegionAvail().x, float(rows) * b + 2}, b, false);
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopStyleVar();
  if (bar->tools.empty()) ImGui::TextDisabled("Empty. Drag commands here from the list, or double-click them.");

  // The one that is picked.
  if (editTool_ >= 0 && editTool_ < int(bar->tools.size())) {
    Tool& t = bar->tools[std::size_t(editTool_)];
    const Tool was = t;
    if (t.gap() && l.named) {
      ImGui::SetNextItemWidth(200 * k);
      ImGui::InputTextWithHint("title of the group", "None", &t.tip);
    } else if (t.gap()) ImGui::TextUnformatted("A gap between buttons");
    else {
      drawIcon3d(ImGui::GetWindowDrawList(), t.icon.empty() ? t.left : t.icon, ImGui::GetCursorScreenPos(), 44 * k, ImGui::GetColorU32(ImGuiCol_Text), iconAccent());
      ImGui::Dummy({50 * k, 44 * k});
      ImGui::SameLine();
      ImGui::BeginGroup();
      commandField("click##toolleft", t.left, 230 * k);
      commandField("right click##toolright", t.right, 230 * k);
      ImGui::EndGroup();
      ImGui::SetNextItemWidth(150 * k);
      ImGui::InputTextWithHint("picture of", "another command's picture", &t.icon);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(170 * k);
      ImGui::InputTextWithHint("words", "what it says under the mouse", &t.tip);
      if (l.named) {
        ImGui::SetNextItemWidth(150 * k);
        ImGui::InputTextWithHint("name", toolName(t.left, bar->name).c_str(), &t.name);
        ImGui::SameLine();
        ImGui::Checkbox("Large", &t.big);
      }
      if (ImGui::TreeNode("Relatives, behind its small triangle")) {
        static std::string text;
        static std::pair<std::string, int> of;
        if (of != std::pair{editBar_, editTool_}) {
          of = {editBar_, editTool_}, text.clear();
          for (auto& m : t.more) text += m.left + (m.right.empty() ? "" : " | " + m.right) + "\n";
        }
        if (ImGui::InputTextMultiline("##more", &text, {-1, 90 * k})) {
          t.more.clear();
          std::istringstream in(text);
          auto trim = [](std::string s) {
            const auto a = s.find_first_not_of(" \t\r"), z = s.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : s.substr(a, z - a + 1);
          };
          for (std::string line; std::getline(in, line);) {
            const auto cut = line.find('|');
            Tool m;
            m.left = trim(line.substr(0, cut));
            if (cut != std::string::npos) m.right = trim(line.substr(cut + 1));
            if (!m.left.empty()) t.more.push_back(m);
          }
        }
        ImGui::TextDisabled("One command to a line; after | what a right click does.");
        ImGui::TreePop();
      }
    }
    if (!(t == was)) bar->own = true;
    if (ImGui::Button("Take it away")) l.take(editBar_, editTool_), editTool_ = -1;
    else {
      ImGui::SameLine();
      if (ImGui::Button("Gap after it")) l.insert(editBar_, editTool_ + 1, Tool{"|", "", "", "", {}});
    }
  }
  // Every command there is.
  ImGui::SeparatorText("Commands");
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##commandfind", "Find a command", &commandFind_);
  static std::string found = "?";
  static std::vector<std::string> names;
  if (found != commandFind_) {
    found = commandFind_, names = completeCommand(commandFind_);
    if (found.empty()) std::sort(names.begin(), names.end(), [](auto& a, auto& b) { return std::pair{a[0] == '-', a} < std::pair{b[0] == '-', b}; });
    for (auto& [n, t] : macros_) if (lower(n).find(lower(found)) != std::string::npos) names.insert(names.begin(), n);
  }
  ImGui::BeginChild("commands", {0, std::max(120 * k, ImGui::GetContentRegionAvail().y - 4)}, ImGuiChildFlags_Borders);
  ImGuiListClipper clip;
  const float line = 24 * k;
  clip.Begin(int(names.size()), line);
  while (clip.Step())
    for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
      const std::string& n = names[std::size_t(i)];
      const ImVec2 p = ImGui::GetCursorScreenPos();
      ImGui::PushID(i);
      ImGui::Selectable("##c", false, ImGuiSelectableFlags_AllowDoubleClick, {0, line - ImGui::GetStyle().ItemSpacing.y});
      ImGui::PopID();
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
          const int at = editTool_ >= 0 ? editTool_ + 1 : int(bar->tools.size());
          l.insert(editBar_, at, Tool{n, "", "", "", {}});
          editTool_ = at;
        } else toolDrag_ = {Tool{n, "", "", "", {}}, "", -2, ImGui::GetIO().MousePos, false};
      }
      auto* dl = ImGui::GetWindowDrawList();
      drawIcon3d(dl, n, {p.x + 2 * k, p.y}, 18 * k, ImGui::GetColorU32(ImGuiCol_Text), iconAccent());
      dl->AddText({p.x + 28 * k, p.y + 2 * k}, ImGui::GetColorU32(ImGuiCol_Text), n.c_str());
      auto* c = CommandRegistry::instance().find(n);
      auto* w = c ? nullptr : findAppCommand(n);
      if (c || w) dl->AddText({p.x + 190 * k, p.y + 2 * k}, ImGui::GetColorU32(ImGuiCol_TextDisabled), (c ? c->help : w->help).c_str());
    }
  ImGui::EndChild();
  ImGui::EndChild();
}

}  // namespace ak::app

namespace ak::app {

void App::askUnits(std::optional<LengthUnit> to) {
  unitsTo_ = to.value_or(doc_.state().units);
  unitsScale_ = true;
  showUnits_ = true;
}

void App::unitsWindow() {
  if (!showUnits_) return;
  const ImVec2 mid = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Change units", &showUnits_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) {  // the keys stay on the command line
    ImGui::Text("The file is in %s now.", unitName(doc_.state().units));
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    if (ImGui::BeginCombo("Change to", unitName(unitsTo_))) {
      for (auto u : {LengthUnit::Millimetre, LengthUnit::Centimetre, LengthUnit::Metre, LengthUnit::Inch, LengthUnit::Foot})
        if (ImGui::Selectable(unitName(u), u == unitsTo_)) unitsTo_ = u;
      ImGui::EndCombo();
    }
    ImGui::Checkbox("Scale the model, so every size stays the same", &unitsScale_);
    const double f = unitToMm(doc_.state().units) / unitToMm(unitsTo_);
    if (unitsTo_ != doc_.state().units) {
      if (unitsScale_) ImGui::TextDisabled("What reads 1000 %s will read %g %s.", unitName(doc_.state().units), 1000 * f, unitName(unitsTo_));
      else ImGui::TextDisabled("The numbers stay: 1000 %s becomes 1000 %s.", unitName(doc_.state().units), unitName(unitsTo_));
    }
    ImGui::BeginDisabled(unitsTo_ == doc_.state().units);
    if (ImGui::Button("OK")) showUnits_ = false, changeUnits(unitsTo_, unitsScale_);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) showUnits_ = false;
  }
  ImGui::End();
  if (!showUnits_ && asking_ && asking_->name.rfind("Units", 0) == 0) asking_.reset();  // answered by mouse
}

}  // namespace ak::app
