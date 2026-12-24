// Taking over the keyboard shortcuts and short names someone has in Rhino: finds them, shows what
// each would do here, and keeps the ones left ticked. Rhino's own files are only read.
#include "app.hpp"
#include "chord.hpp"
#include "file_dialog.hpp"
#include "rhino_keys.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::optional<std::string> fileText(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > 64u << 20) return std::nullopt;
  std::ifstream f(p, std::ios::binary);
  if (!f) return std::nullopt;
  return std::string(std::istreambuf_iterator<char>(f), {});
}

fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string toUtf8(const fs::path& p) {
  const auto u = p.u8string();
  return {u.begin(), u.end()};
}

// The settings files of the Rhinos on this computer, the newest Rhino first.
std::vector<std::pair<std::string, fs::path>> rhinosHere() {
  std::vector<std::pair<std::string, fs::path>> out;
#ifdef _WIN32
  const wchar_t* base = _wgetenv(L"APPDATA");
#else
  const char* base = std::getenv("APPDATA");
#endif
  if (!base) return out;
  std::error_code ec;
  for (auto& v : fs::directory_iterator(fs::path(base) / "McNeel" / "Rhinoceros", ec)) {
    const fs::path f = v.path() / "settings" / "settings-Scheme__Default.xml";
    if (std::error_code e; fs::is_regular_file(f, e)) out.push_back({toUtf8(v.path().filename()), f});
  }
  std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return std::atof(a.first.c_str()) > std::atof(b.first.c_str()); });
  return out;
}
}  // namespace

int App::knownCommand(const std::string& name) const {
  if (auto* c = CommandRegistry::instance().find(name)) return name.size() < 4 && lower(c->name) != lower(name) ? 3 : c->inputs.empty() && !c->next ? 2 : 1;
  if (auto* c = findAppCommand(name)) {
    static const std::set<std::string> words = {"Osnap", "SetView", "Layer", "SelectionFilter", "Gumball"};   // take words that are commands too
    return c->ask.empty() && c->options.empty() && !words.count(c->name) ? 2 : 1;
  }
  return aliasFor(name) ? 3 : 0;
}

namespace {
// "Line's option Vertical" when a modelling command is given a word it doesn't know, else "".
std::string missingOption(const std::string& line) {
  std::size_t from = 0;
  for (bool more = true; more;) {
    const auto cut = line.find("; ", from);
    std::istringstream words(line.substr(from, cut == std::string::npos ? cut : cut - from));
    more = cut != std::string::npos, from = cut + 2;
    std::string head, w;
    words >> head;
    const CommandDef* def = CommandRegistry::instance().find(head);
    if (!def || !(words >> w)) continue;
    if (def->name == "CPlane")   // the window's own (extra_commands.cpp)
      for (const char* k : {"undo", "redo", "world", "object", "surface", "curve", "3point", "elevation", "origin"}) if (lower(w) == k) w.clear();
    if (w.empty()) continue;
    Document empty;
    CommandSession s(empty);
    s.setScripted(true);
    s.start(def->name);
    std::vector<std::string> takes{"all", "last", "pause", "yes", "no"};
    auto offer = [&](const std::vector<OptionSpec>& o) { for (auto& x : o) takes.push_back(x.name), takes.insert(takes.end(), x.values.begin(), x.values.end()); };
    offer(s.options());
    bool free = s.status() != CommandSession::Status::Collecting;
    auto input = [&](const InputSpec& i) {
      free |= i.kind != InputKind::Point && i.kind != InputKind::Number && i.kind != InputKind::Objects && i.kind != InputKind::Choice;
      takes.insert(takes.end(), i.choices.begin(), i.choices.end());
      offer(i.options);
    };
    if (s.currentInput()) input(*s.currentInput());
    for (auto& i : def->inputs) input(i);
    if (free) continue;
    do {
      const std::string l = lower(w.substr(0, w.find('=')));
      if (l.empty() || !std::isalpha((unsigned char)l[0])) continue;
      if (std::none_of(takes.begin(), takes.end(), [&](auto& t) { return lower(t).rfind(l, 0) == 0; })) return def->name + "'s option " + w;
    } while (words >> w);
  }
  return "";
}
}  // namespace

// True when the file held something; the window then shows it.
bool App::readRhino(const std::string& path, const std::string& from) {
  const auto text = fileText(fromUtf8(path));
  if (!text) return print("Could not read " + path), false;
  const RhinoKeys got = readRhinoKeys(*text);
  rhino_ = {};
  rhino_.from = from.empty() ? toUtf8(fromUtf8(path).filename()) : from;
  rhino_.unread = got.unread;
  if (got.empty()) {
    print("There are no keyboard shortcuts or aliases in " + rhino_.from + ". In Rhino, OptionsExport saves both, and Options > Aliases > Export saves the aliases.");
    return false;
  }
  auto add = [&](bool key, const std::string& name, const std::string& macro) {
    RhinoRow r;
    r.key = key, r.name = name;
    if (!macro.empty()) {
      const Translated t = fromRhinoMacro(macro, [&](const std::string& n) { return knownCommand(n); });
      r.line = t.line, r.missing = t.missing.empty() ? missingOption(t.line) : t.missing;
      // A view style of their own, or one that isn't here.
      const std::string l = lower(t.line);
      if (l.rfind("setdisplaymode ", 0) == 0) {
        const std::string mode = t.line.substr(15);
        bool fits = false;
        for (const char* m : {"wireframe", "shaded", "rendered", "ghosted", "xray"}) fits |= lower(mode) == m;
        if (!fits) r.missing = "the view style " + mode;
      }
    }
    if (key) {
      bool is = false;
      for (auto& s : shortcuts()) if (lower(s.chord) == lower(name)) r.now = s.command, is = true;
      if (macro.empty() && (!is || r.now.empty())) return;   // nothing to switch off
    } else {
      if (auto k = aliasFor(name)) r.now = k->second;
      else if (auto* c = CommandRegistry::instance().find(name)) r.now = c->name;
      else if (auto* w = findAppCommand(name)) r.now = w->name;
    }
    // Said another way, but the same.
    auto plain = [](const std::string& line) {
      static const std::pair<const char*, const char*> k[] = {{"zoom window", "zoom"}, {"zoom all extents", "zoom all"}, {"camera toggle", "camera"}, {"gumball toggle", "gumball"}, {"grid showgrid showgridaxes", "grid"},
                                                              {"autoaligncplane l", "autoaligncplane locked"}, {"autoaligncplane mode c", "autoaligncplane mode cycle"}};
      const std::string l = lower(line);
      for (auto& [a, b] : k) if (l == a) return std::string(b);
      return l;
    };
    if (plain(r.now) == plain(r.line) && r.missing.empty()) return void(++rhino_.same);
    r.take = r.missing.empty();
    rhino_.rows.push_back(std::move(r));
  };
  for (auto& [k, m] : got.keys) add(true, k, m);
  for (auto& [a, m] : got.aliases) add(false, a, m);
  std::stable_sort(rhino_.rows.begin(), rhino_.rows.end(), [](auto& a, auto& b) { return a.missing.empty() > b.missing.empty(); });
  if (rhino_.rows.empty()) return print("All " + std::to_string(rhino_.same) + " shortcuts and aliases in " + rhino_.from + " are here already"), true;
  rhino_.show = true;
  return true;
}

// From the Rhino on this computer, or a file when there is none.
void App::importRhino(const std::string& path) {
  if (!path.empty()) return void(readRhino(path));
  rhinos_.clear();
  for (auto& [v, f] : rhinosHere()) rhinos_.push_back({"Rhino " + v.substr(0, v.find('.')), toUtf8(f)});
  for (auto& [name, f] : rhinos_)
    if (readRhino(f, name)) return;
  importRhinoFile();
}
void App::importRhinoFile() {
  const std::string p = openFileDialog("Rhino's shortcuts or aliases", {{"Rhino options or aliases", {"ini", "xml", "txt"}}});
  if (!p.empty()) readRhino(p);
}

void App::takeRhino() {
  int keys = 0, names = 0;
  for (auto& r : rhino_.rows) {
    if (!r.take || !r.missing.empty()) continue;
    if (r.key) {
      std::erase_if(keyOverrides_, [&](auto& e) { return lower(e.first) == lower(r.name); });
      keyOverrides_[r.name] = r.line, ++keys;
    } else aliases_[lower(r.name)] = r.line, ++names;
  }
  shortcuts_.clear();
  savePrefs();
  print("Took over " + std::to_string(keys) + (keys == 1 ? " shortcut" : " shortcuts") + " and " + std::to_string(names) + (names == 1 ? " alias" : " aliases") + " from " + rhino_.from);
  rhino_.show = false;
}

void App::rhinoWindow() {
  if (!rhino_.show) return;
  const float k = ImGui::GetFontSize() / 13.0f;
  const ImVec2 mid = ImGui::GetMainViewport()->GetCenter(), room = ImGui::GetMainViewport()->WorkSize;
  ImGui::SetNextWindowPos(mid, ImGuiCond_Appearing, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({std::min(720 * k, room.x * 0.9f), std::min(500 * k, room.y * 0.8f)}, ImGuiCond_Appearing);
  if (rhino_.fresh) ImGui::SetNextWindowFocus(), rhino_.fresh = false;
  if (ImGui::Begin("Shortcuts from Rhino", &rhino_.show, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
    int take = 0, can = 0;
    for (auto& r : rhino_.rows) can += r.missing.empty(), take += r.take && r.missing.empty();
    ImGui::TextWrapped("From %s, for the 3D and BIM screens. Untick what you don't want.", rhino_.from.c_str());
    std::string more;
    if (rhino_.same) more = std::to_string(rhino_.same) + (rhino_.same == 1 ? " more does" : " more do") + " the same here already. ";
    if (!rhino_.unread.empty()) more += "Keys that can't be used here: " + std::to_string(rhino_.unread.size()) + ". ";
    if (!more.empty()) ImGui::TextDisabled("%s", more.c_str());
    if (ImGui::BeginTable("rows", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, {0, -ImGui::GetFrameHeightWithSpacing() - 4 * k})) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("##take", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() + 4 * k);
      ImGui::TableSetupColumn("Keys or alias", ImGuiTableColumnFlags_WidthStretch, 0.24f);
      ImGui::TableSetupColumn("Runs", ImGuiTableColumnFlags_WidthStretch, 0.42f);
      ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch, 0.34f);
      ImGui::TableHeadersRow();
      for (std::size_t i = 0; i < rhino_.rows.size(); ++i) {
        auto& r = rhino_.rows[i];
        ImGui::PushID(int(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool fits = r.missing.empty();
        ImGui::BeginDisabled(!fits);
        ImGui::Checkbox("##t", &r.take);
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(r.name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.line.empty() ? "(nothing)" : r.line.c_str());
        ImGui::TableNextColumn();
        if (!fits) ImGui::TextUnformatted(r.missing == "a script" ? "A script made for Rhino" : (AK_APP_NAME " doesn't have " + r.missing).c_str());
        else ImGui::TextDisabled("%s", r.now.c_str());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !fits) ImGui::SetTooltip("%s", (AK_APP_NAME " doesn't have " + r.missing).c_str());
        ImGui::EndDisabled();
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    ImGui::BeginDisabled(!take);
    if (ImGui::Button(("Use these " + std::to_string(take)).c_str())) takeRhino();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) rhino_.show = false;
    ImGui::SameLine();
    bool all = take == can;
    if (ImGui::Checkbox("All", &all)) for (auto& r : rhino_.rows) r.take = all && r.missing.empty();
    ImGui::SameLine(0, 24 * k);
    for (std::size_t i = 0; rhinos_.size() > 1 && i < rhinos_.size(); ++i) {
      ImGui::BeginDisabled(rhinos_[i].first == rhino_.from);
      const auto of = rhinos_[i];
      if (ImGui::Button(of.first.c_str())) readRhino(of.second, of.first);
      ImGui::EndDisabled();
      ImGui::SameLine();
    }
    if (ImGui::Button("From a file...")) importRhinoFile();
  }
  ImGui::End();
}

}  // namespace ak::app
