// Things made up of many files. The sheet set: the sheets of a whole job in one list, opened, numbered and plotted together.
#include "ui.hpp"

#include "../file_dialog.hpp"

#include <akriti/draft/file.hpp>
#include <akriti/draft/sheetset.hpp>
#include <akriti/layouts.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace ak::app {

using namespace ak::draft;

namespace {
namespace fs = std::filesystem;
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
const std::vector<FileFilter> kSet{{"Sheet set of " AK_APP_NAME, {"aksheets"}}}, kDrawings{{"Drawings", {"dwg", "dxf", "akd"}}};
bool there(const std::string& p) { std::error_code ec; return fs::exists(u8(p), ec); }
}  // namespace

// The file is written after every change, and what the open drawings say about the set follows.
void DraftUi::keepSet() {
  auto& set = SheetSet::current();
  if (!set) return;
  if (!writeText(set.path, set.write())) print("Could not write " + set.path + ".");
  for (auto& k : docs_) k->db.updateFields(false);
}

bool DraftUi::openSet(std::string file) {
  if (file.empty()) file = openFileDialog("Open a sheet set", kSet);
  if (file.empty()) return false;
  auto t = readText(file);
  std::string why = "It could not be read.";
  SheetSet s;
  if (!t || !s.read(*t, file, why)) { print("Could not open " + str(u8(file).filename()) + ". " + why); return false; }
  SheetSet::current() = std::move(s);
  setSel_ = -1;
  prefs_.sheetSet = file;
  savePrefs();
  for (auto& k : docs_) k->db.updateFields(false);
  print("Sheet set " + SheetSet::current().name + ", " + std::to_string(SheetSet::current().sheets.size()) + " sheet(s).");
  return true;
}

void DraftUi::newSet() {
  std::string p = saveFileDialog("New sheet set", kSet, (d().path.empty() ? std::string("Sheets") : str(u8(d().path).stem())) + ".aksheets");
  if (p.empty()) return;
  if (lower(str(u8(p).extension())) != ".aksheets") p += ".aksheets";
  SheetSet s;
  s.path = p;
  s.name = str(u8(p).stem());
  SheetSet::current() = s;
  setSel_ = -1;
  prefs_.sheetSet = p;
  savePrefs();
  // The drawing at hand is where most sets start.
  if (!d().path.empty()) addSheets(d().path);
  keepSet();
  print("New sheet set " + s.name + ".");
}

// All sheets of a drawing that have something on them.
int DraftUi::addSheets(const std::string& file) {
  auto& set = SheetSet::current();
  const Drawing* open = nullptr;
  for (auto& k : docs_) if (!k->path.empty() && sameName(k->path, file)) open = k.get();
  MemDb mine;
  std::string notes;
  if (!open && !readFile(file, mine, notes)) { print("Could not read " + str(u8(file).filename()) + ". " + notes); return 0; }
  const MemDb& db = open ? open->db : mine;
  const std::string group = setSel_ >= 0 && setSel_ < int(set.sheets.size()) ? set.sheets[std::size_t(setSel_)].group : "";
  int n = 0, had = 0;
  for (auto& l : db.tables().layouts) {
    if (db.orderOf(l.name).empty()) continue;
    if (set.find(file, l.name)) { ++had; continue; }
    Sheet s;
    s.file = file;
    s.layout = l.name;
    s.group = group;
    s.number = set.nextNumber(group);
    const bool plain = lower(l.name).rfind("layout", 0) == 0;
    s.title = plain ? str(u8(file).stem()) : l.name;
    set.put(s);
    ++n;
  }
  if (!n) print(had ? "Its sheets are in the set already." : str(u8(file).filename()) + " has no sheets with anything on them. Set one up in a layout tab first.");
  else print(std::to_string(n) + " sheet(s) added from " + str(u8(file).filename()) + ".");
  return n;
}

std::vector<std::string> DraftUi::printSheets(std::uint64_t key) {
  std::vector<std::string> out;
  if (const Drawing* k = find(key))
    for (auto& l : k->db.tables().layouts)
      if (!k->db.orderOf(l.name).empty()) out.push_back(l.name);
  return out;
}

layouts::Page DraftUi::printPage(std::uint64_t key, const std::string& layout, const std::string& colours, std::map<LayerId, std::string>* layers) {
  const Drawing* k = find(key);
  if (!k) throw std::runtime_error("that drawing is not open");
  PlotJob j = plotJob(k->db, layout);
  j.folder = k->folder;
  if (!colours.empty()) j.colours = colours, j.plotStyles.clear();
  std::map<std::string, LayerId> ids;
  layouts::Page page = plotPage(k->db, j, &ids);
  if (layers)
    for (auto& [name, id] : ids) (*layers)[id] = name;
  return page;
}

// A drawing of its own for a new sheet: a copy of the set's starting drawing, or an empty one with a single layout.
bool DraftUi::newSheet(const std::string& number, const std::string& title, const std::string& group) {
  auto& set = SheetSet::current();
  std::string base = (number.empty() ? "" : number + " ") + title;
  for (char& c : base) if (std::string("\\/:*?\"<>|").find(c) != std::string::npos) c = '-';
  while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
  if (base.empty()) { print("Give the sheet a number or a title first."); return false; }
  const std::string file = str(u8(set.path).parent_path() / u8(base + ".dwg"));
  if (there(file)) { print(base + ".dwg is there already. Add it from its drawing, or use another title."); return false; }
  newDrawing();
  std::string layout = "Sheet";
  if (!set.base.empty()) {
    std::string notes;
    MemDb q;
    if (readFile(set.base, q, notes, &d().source)) {
      d().db = std::move(q);
      layout = d().db.tables().layouts.empty() ? layout : d().db.tables().layouts[0].name;
      for (auto& l : d().db.tables().layouts) if (!d().db.orderOf(l.name).empty()) { layout = l.name; break; }
    } else print("Could not read " + str(u8(set.base).filename()) + ", so the sheet starts empty. " + notes);
  }
  if (d().db.tables().layouts.empty() || set.base.empty()) {
    Tables t = d().db.tables();
    LayoutDef l;
    l.name = layout;
    t.layouts = {l};
    d().db.setTables(t);
  }
  Sheet s{number, title, file, layout, group, true};
  set.put(s);
  if (!saveTo(file)) { std::erase(set.sheets, s); return false; }
  for (std::size_t i = 0; i < set.sheets.size(); ++i) if (set.sheets[i] == s) setSel_ = int(i);
  request({"space", layout, {}});
  keepSet();
  if (d().db.updateFields(true)) save(false);
  return true;
}

void DraftUi::openSheet(const Sheet& s) {
  if (!there(s.file)) { print(s.file + " is not there. Use \"Find drawing\" to say where it went."); return; }
  const std::string layout = s.layout;
  if (!open(s.file)) return;
  auto& ls = d().db.tables().layouts;
  auto l = std::find_if(ls.begin(), ls.end(), [&](auto& q) { return sameName(q.name, layout); });
  if (l == ls.end()) { print("The drawing has no sheet called " + layout + " any more."); return; }
  request({"space", l->name, {}});
}

// One page of the set at each frame, so the screen goes on and it can be stopped.
void DraftUi::plotSet() {
  if (!book_) return;
  auto& b = *book_;
  if (b.at < b.sheets.size()) {
    const Sheet s = b.sheets[b.at++];
    const Drawing* k = nullptr;
    for (auto& q : docs_) if (!q->path.empty() && sameName(q->path, s.file)) k = q.get();
    if (!k) {
      if (!b.read || !sameName(b.read->path, s.file)) {
        b.read = std::make_unique<Drawing>([](const std::string&) {});
        std::string notes;
        if (!readFile(s.file, b.read->db, notes)) { b.missed += "\n  " + s.number + " " + s.title + ": " + (there(s.file) ? notes : str(u8(s.file).filename()) + " is not there"); b.read.reset(); return; }
        b.read->path = s.file;
        b.read->folder = str(u8(s.file).parent_path());
        loadXrefs(*b.read);
        b.read->db.file = s.file;
        b.read->db.updateFields(true);
      }
      k = b.read.get();
    }
    const auto& ls = k->db.tables().layouts;
    auto l = std::find_if(ls.begin(), ls.end(), [&](auto& q) { return sameName(q.name, s.layout); });
    if (l == ls.end()) { b.missed += "\n  " + s.number + " " + s.title + ": no sheet called " + s.layout; return; }
    PlotJob j = plotJob(k->db, l->name);
    j.folder = k->folder;
    b.pdf.add(k->db, j, (s.number.empty() ? "" : s.number + "  ") + s.title);
    return;
  }
  auto done = std::move(book_);
  if (!done->missed.empty()) print("Not plotted:" + done->missed);
  if (!done->pdf.pages()) { print("Nothing to plot."); return; }
  if (!writeText(done->to, done->pdf.finish())) { print("Could not write " + done->to + ". Is it open in another program?"); return; }
  print("Plotted " + std::to_string(done->pdf.pages()) + " sheet(s) to " + str(u8(done->to).filename()) + ".");
  if (done->show) openWithSystem(done->to);
}

void DraftUi::sheetWindow() {
  plotSet();
  if (!sheets_) return;
  auto& set = SheetSet::current();
  static bool tried = false;
  if (!set && !tried) { tried = true; if (!prefs_.sheetSet.empty() && there(prefs_.sheetSet)) openSet(prefs_.sheetSet); }
  if (beginWindow("Sheet set", &sheets_, {620, 440}, ui_, true)) {
    const ImVec2 b{0, 26 * ui_};
    if (iconButton("n", "NEW", "New set", {96 * ui_, b.y}, false, "", 2)) newSet();
    ImGui::SameLine();
    if (iconButton("o", "OPEN", "Open set", {100 * ui_, b.y}, false, "", 2)) openSet("");
    if (!set) {
      ImGui::Spacing();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted("A sheet set is the list of all sheets of a job, from as many drawings as you like. It opens them, numbers them and plots them into one PDF.");
      ImGui::Spacing();
      ImGui::TextUnformatted("New set starts with the sheets of the drawing you have open.");
      ImGui::PopTextWrapPos();
      ImGui::End();
      return;
    }
    ImGui::SameLine(0, 16 * ui_);
    if (iconButton("a", "LAYOUT", "Add from a drawing", {160 * ui_, b.y}, false, "Every sheet of it that has something on it", 2)) if (auto p = openFileDialog("Add the sheets of which drawing?", kDrawings); !p.empty() && addSheets(p)) keepSet();
    ImGui::SameLine();
    if (iconButton("s", "NEW", "New sheet", {104 * ui_, b.y}, false, "A new drawing for it, beside the set", 2)) {
      newSheet_.group = setSel_ >= 0 && setSel_ < int(set.sheets.size()) ? set.sheets[std::size_t(setSel_)].group : "";
      newSheet_.number = set.nextNumber(newSheet_.group);
      newSheet_.title.clear();
      ImGui::OpenPopup("New sheet");
    }
    if (ImGui::BeginPopupModal("New sheet", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::SetNextItemWidth(90 * ui_);
      ImGui::InputText("Number", &newSheet_.number);
      ImGui::SetNextItemWidth(260 * ui_);
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter = ImGui::InputText("Title", &newSheet_.title, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SetNextItemWidth(260 * ui_);
      ImGui::InputText("Group", &newSheet_.group);
      ImGui::TextDisabled("%s", set.base.empty() ? "Starts as an empty A3 sheet" : ("A copy of " + str(u8(set.base).filename())).c_str());
      ImGui::SameLine();
      if (ImGui::SmallButton("Start from...")) if (auto p = openFileDialog("Which drawing are new sheets copied from?", kDrawings); !p.empty()) set.base = p, keepSet();
      if (!set.base.empty()) { ImGui::SameLine(); if (ImGui::SmallButton("Empty")) set.base.clear(), keepSet(); }
      ImGui::Spacing();
      if (ImGui::Button("Make it", {90 * ui_, 0}) || enter) if (newSheet(newSheet_.number, newSheet_.title, newSheet_.group)) ImGui::CloseCurrentPopup();
      ImGui::SameLine();
      if (ImGui::Button("Cancel", {90 * ui_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    bool changed = false;
    ImGui::SetNextItemWidth(220 * ui_);
    ImGui::InputText("##name", &set.name);
    ImGui::SetItemTooltip("The name of the set");
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##about", "A line about the job", &set.about);
    changed |= ImGui::IsItemDeactivatedAfterEdit();

    const int n = int(set.sheets.size());
    if (setSel_ >= n) setSel_ = -1;
    const Sheet* go = nullptr;
    const float low = (setSel_ >= 0 ? 3 : 1) * ImGui::GetFrameHeightWithSpacing() + 4 * ui_;
    if (ImGui::BeginTable("t", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable, {0, -low})) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("PDF", ImGuiTableColumnFlags_WidthFixed, 34 * ui_);
      ImGui::TableSetupColumn("No.", ImGuiTableColumnFlags_WidthFixed, 70 * ui_);
      ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 2);
      ImGui::TableSetupColumn("Drawing and sheet", ImGuiTableColumnFlags_WidthStretch, 1.6f);
      ImGui::TableHeadersRow();
      static std::map<std::string, std::pair<double, bool>> seen;     // looking at the disk now and then is enough
      for (auto& g : set.groups()) {
        if (!g.empty()) {
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(1);
          ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(120, 185, 250, 255));
          ImGui::Selectable(g.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_Disabled);
          ImGui::PopStyleColor();
        }
        for (int i = 0; i < n; ++i) {
          auto& s = set.sheets[std::size_t(i)];
          if (!sameName(s.group, g)) continue;
          auto& k = seen[s.file];
          if (k.first == 0 || ImGui::GetTime() - k.first > 5) k = {ImGui::GetTime() + 1e-3, there(s.file)};
          ImGui::PushID(i);
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {2 * ui_, 1 * ui_});
          changed |= ImGui::Checkbox("##p", &s.plot);
          ImGui::PopStyleVar();
          ImGui::TableNextColumn();
          if (ImGui::Selectable((s.number + "##row").c_str(), setSel_ == i, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
            setSel_ = i;
            if (ImGui::IsMouseDoubleClicked(0)) go = &s;
          }
          ImGui::SetItemTooltip("%s", k.second ? "Double click opens it" : "The drawing is not there");
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(s.title.c_str());
          ImGui::TableNextColumn();
          const std::string where = str(u8(s.file).filename()) + "  " + s.layout;
          if (k.second) ImGui::TextDisabled("%s", where.c_str()); else ImGui::TextColored({1, 0.5f, 0.45f, 1}, "%s", where.c_str());
          ImGui::PopID();
        }
      }
      ImGui::EndTable();
    }
    if (setSel_ >= 0) {
      ImGui::PushID(setSel_);
      auto& s = set.sheets[std::size_t(setSel_)];
      ImGui::SetNextItemWidth(80 * ui_);
      ImGui::InputText("##no", &s.number);
      ImGui::SetItemTooltip("Number");
      changed |= ImGui::IsItemDeactivatedAfterEdit();
      ImGui::SameLine();
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 176 * ui_);
      ImGui::InputTextWithHint("##ti", "Title", &s.title);
      changed |= ImGui::IsItemDeactivatedAfterEdit();
      ImGui::SameLine();
      ImGui::SetNextItemWidth(-FLT_MIN);
      static std::string group;                            // moves the sheet, so only once it is typed out
      static int groupOf = -1;
      std::string now = groupOf == setSel_ ? group : s.group;
      ImGui::InputTextWithHint("##gr", "Group", &now);
      if (ImGui::IsItemActive()) groupOf = setSel_, group = now;
      const bool to = ImGui::IsItemDeactivatedAfterEdit();
      if (ImGui::IsItemDeactivated()) groupOf = -1;
      auto step = [&](int by) {
        const Sheet q = s;
        if (!set.move(std::size_t(setSel_), by)) return;
        for (int i = 0; i < n; ++i) if (set.sheets[std::size_t(i)] == q) setSel_ = i;
        changed = true;
      };
      if (ImGui::Button("Open")) go = &s;
      ImGui::SameLine();
      if (ImGui::Button("Up")) step(-1);
      ImGui::SameLine();
      if (ImGui::Button("Down")) step(1);
      ImGui::SameLine();
      if (ImGui::Button("Take out")) { set.sheets.erase(set.sheets.begin() + setSel_); setSel_ = -1; changed = true; }
      ImGui::SetItemTooltip("Out of the list only, the drawing stays");
      if (setSel_ >= 0) {
        ImGui::SameLine();
        if (ImGui::Button("Find drawing...")) if (auto p = openFileDialog("Where is this drawing?", kDrawings); !p.empty()) {
          const std::string was = set.sheets[std::size_t(setSel_)].file;
          for (auto& q : set.sheets) if (sameName(q.file, was)) q.file = p;
          changed = true;
        }
        if (to) { Sheet q = set.sheets[std::size_t(setSel_)]; set.sheets.erase(set.sheets.begin() + setSel_); q.group = now; set.put(q); for (int i = 0; i < n; ++i) if (set.sheets[std::size_t(i)] == q) setSel_ = i; changed = true; go = nullptr; }
      }
      ImGui::PopID();
    }
    int pages = 0;
    for (auto& s : set.sheets) pages += s.plot;
    if (book_) {
      ImGui::PushStyleColor(ImGuiCol_PlotHistogram, IM_COL32(58, 120, 190, 255));
      ImGui::ProgressBar(float(book_->at) / float(std::max<std::size_t>(1, book_->sheets.size())), {240 * ui_, 0}, ("Plotting " + std::to_string(std::min(book_->at + 1, book_->sheets.size())) + " of " + std::to_string(book_->sheets.size())).c_str());
      ImGui::PopStyleColor();
      ImGui::SameLine();
      if (ImGui::Button("Stop")) book_.reset(), print("Plotting stopped.");
    } else {
      ImGui::BeginDisabled(!pages);
      if (ImGui::Button(("Plot " + std::to_string(pages) + (pages == 1 ? " sheet" : " sheets") + " to PDF...").c_str())) {
        std::string p = saveFileDialog("Plot the sheet set to PDF", {{"PDF", {"pdf"}}}, set.name + ".pdf");
        if (!p.empty()) {
          if (lower(str(u8(p).extension())) != ".pdf") p += ".pdf";
          book_ = std::make_unique<Book>();
          book_->to = p;
          book_->show = setShow_;
          for (auto& g : set.groups()) for (auto& s : set.sheets) if (s.plot && sameName(s.group, g)) book_->sheets.push_back(s);
        }
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::Checkbox("Open it afterwards", &setShow_);
      ImGui::SameLine();
      ImGui::BeginDisabled(!n);
      if (ImGui::Button("Put the list in the drawing")) { ses().str["tablecells"] = set.list(false); ses().num["tablecol"] = 0; ses().num["tablerow"] = 0; run("-TABLE"); }
      ImGui::EndDisabled();
    }
    if (changed) keepSet();
    if (go) { const Sheet s = *go; openSheet(s); }
  }
  ImGui::End();
}

// ---- routines and scripts ------------------------------------------------------------------------------------------------

void DraftUi::loadRoutine(const std::string& path, bool atStart) {
  auto t = readText(path);
  const std::string name = str(u8(path).filename());
  if (!t) { print("Could not read " + path + "."); return; }
  auto& f = Scripts::instance().load(ses(), path, *t);
  f.atStart = atStart && (f.trouble.empty() || !f.commands.empty());
  requests();
  std::string all;
  for (auto& c : f.commands) all += (all.empty() ? "" : ", ") + c;
  if (!f.trouble.empty()) print(name + ": " + f.trouble);
  else if (!ses().busy()) print(name + " loaded" + (all.empty() ? "." : ": " + all + "."));
}

void DraftUi::routinesWindow() {
  if (!routines_) return;
  if (beginWindow("Routines and scripts", &routines_, {620, 360}, ui_)) {
    auto& all = Scripts::instance().files;
    if (iconButton("l", "OPEN", "Load...", {90 * ui_, 26 * ui_}, false, "", 2))
      if (auto p = openFileDialog("Load a routine or a script", {{"AutoLISP and scripts", {"lsp", "mnl", "scr"}}, {"All files", {"*"}}}); !p.empty()) loadRoutine(p, false);
    ImGui::SameLine(0, 14 * ui_);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Load only files from people you trust.");
    std::string play;
    std::size_t out = std::size_t(-1);
    std::string again;
    bool changed = false;
    if (ImGui::BeginTable("t", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable, {0, -44 * ui_})) {
      ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch, 1);
      ImGui::TableSetupColumn("Commands, click to run", ImGuiTableColumnFlags_WidthStretch, 1.5f);
      ImGui::TableSetupColumn("Every time", ImGuiTableColumnFlags_WidthFixed, 74 * ui_);
      ImGui::TableSetupColumn("##do", ImGuiTableColumnFlags_WidthFixed, 128 * ui_);
      ImGui::TableHeadersRow();
      for (std::size_t i = 0; i < all.size(); ++i) {
        auto& f = all[i];
        ImGui::PushID(int(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(str(u8(f.path).filename()).c_str());
        ImGui::SetItemTooltip("%s", f.path.c_str());
        ImGui::TableNextColumn();
        if (!f.trouble.empty()) { ImGui::PushTextWrapPos(0); ImGui::TextColored({1, 0.55f, 0.45f, 1}, "%s", f.trouble.c_str()); ImGui::PopTextWrapPos(); }
        float x = 0;
        for (auto& c : f.commands) {
          const float w = ImGui::CalcTextSize(c.c_str()).x + 14 * ui_;
          if (x > 0 && x + w < ImGui::GetContentRegionAvail().x + x) ImGui::SameLine(); else x = 0;
          if (ImGui::Button(c.c_str())) play = c;
          x += w;
        }
        if (f.commands.empty() && f.trouble.empty()) ImGui::TextDisabled("Loaded, no command of its own");
        ImGui::TableNextColumn();
        changed |= ImGui::Checkbox("##s", &f.atStart);
        ImGui::SetItemTooltip("Load it each time " AK_APP_NAME " starts");
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("Again")) again = f.path;
        ImGui::SetItemTooltip("Read the file again after changing it");
        ImGui::SameLine();
        if (ImGui::SmallButton("Take out")) out = i;
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("Runs AutoLISP routines (.lsp) and scripts (.scr). Compiled ones (.fas, .vlx, .arx, .grx) and those with dialog boxes of their own do not run here.");
    ImGui::PopTextWrapPos();
    if (!again.empty()) { bool start = false; for (auto& f : all) if (f.path == again) start = f.atStart; loadRoutine(again, start); changed = true; }
    if (out < all.size()) Scripts::instance().forget(out), changed = true;
    if (changed) writeText(ownFile("routines.txt"), Scripts::instance().write());
    if (!play.empty()) run(play);
  }
  ImGui::End();
}

void DraftUi::messageWindow() {
  if (messages_.empty()) return;
  if (!ImGui::IsPopupOpen("Message")) ImGui::OpenPopup("Message");
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::BeginPopupModal("Message", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::PushTextWrapPos(420 * ui_);
    ImGui::TextUnformatted(messages_[0].c_str());
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    // The Enter that ran the routine does not close it.
    if (ImGui::Button("OK", {90 * ui_, 0}) || (!ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)))) { messages_.erase(messages_.begin()); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
  }
}

}  // namespace ak::app
