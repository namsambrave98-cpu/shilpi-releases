// Less common windows of the Draft persona: settings by name, other drawings' contents, tool palettes, comparing drawings.
#include "ui.hpp"

#include "icons.hpp"

#include "../file_dialog.hpp"

#include <akriti/draft/pdf.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/hatch.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace ak::app {

using namespace ak::draft;

namespace {
constexpr ImU32 kAccent = IM_COL32(86, 170, 255, 255);
std::filesystem::path u8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string fileName(const std::string& p) { const auto n = u8(p).filename().u8string(); return std::string(n.begin(), n.end()); }
}  // namespace

// SYSVDLG
void DraftUi::settingsByName() {
  if (!sysvars_) return;
  if (beginWindow("Settings by name", &sysvars_, {720, 480}, ui_)) {
    static std::string find, name, text;
    ImGui::SetNextItemWidth(240 * ui_);
    ImGui::InputTextWithHint("##f", "Find a setting", &find);
    if (ImGui::BeginTable("t", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 130 * ui_);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 150 * ui_);
      ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableHeadersRow();
      for (auto& v : variables()) {
        if (!find.empty() && lower(v.name + " " + v.help).find(lower(find)) == std::string::npos) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(v.name.c_str());
        ImGui::TableNextColumn();
        ImGui::PushID(v.name.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        std::string now = name == v.name ? text : v.get(ses());
        if (ImGui::InputText("##v", &now, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivatedAfterEdit()) {
          bool ok = true;
          if (now != v.get(ses())) edit(v.name, [&] { ok = v.set(ses(), now); });
          if (!ok) print("\"" + now + "\" is not a value " + v.name + " takes.");
          name.clear();
        } else if (ImGui::IsItemActive()) name = v.name, text = now;
        else if (name == v.name) name.clear();
        ImGui::PopID();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", v.help.c_str());
      }
      ImGui::EndTable();
    }
  }
  ImGui::End();
}

// ADCENTER: what another drawing has, one click from being in this one.
void DraftUi::designCenter() {
  if (!center_) return;
  static std::string from, shown;                          // empty: one of the open drawings, by number
  static std::shared_ptr<MemDb> other;
  static int tab = 0;
  static std::string find;
  if (beginWindow("Design Center", &center_, {620, 500}, ui_)) {
    if (ImGui::Button("Open a drawing...")) {
      const std::string p = openFileDialog("Take things from", {{"Drawings", {"dwg", "dxf", "akd"}}});
      if (!p.empty()) {
        auto k = std::make_shared<MemDb>();
        std::string notes;
        if (readFile(p, *k, notes)) other = k, from = p, shown = fileName(p);
        else print("Could not read " + fileName(p) + ". " + notes);
      }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220 * ui_);
    if (ImGui::BeginCombo("##o", other ? shown.c_str() : "Open drawings")) {
      for (std::size_t i = 0; i < docs_.size(); ++i) if (int(i) != cur_) {
        ImGui::PushID(int(i));
        if (ImGui::Selectable(docs_[i]->name.c_str())) {
          other = std::make_shared<MemDb>();
          other->setTables(docs_[i]->db.tables());
          shown = docs_[i]->name;
        }
        ImGui::PopID();
      }
      if (docs_.size() < 2) ImGui::TextDisabled("No other drawing is open.");
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##f", "Find", &find);
    auto fits = [&](const std::string& n) { return find.empty() || lower(n).find(lower(find)) != std::string::npos; };
    if (!other) ImGui::TextWrapped("Open a drawing to see its blocks, layers and styles. Click one to bring it into this drawing.");
    else if (ImGui::BeginTabBar("k")) {
      const Tables& t = other->tables();
      const Tables& here = d().db.tables();
      const char* names[] = {"Blocks", "Layers", "Line types", "Text styles", "Dimension styles"};
      for (int i = 0; i < 5; ++i) if (ImGui::BeginTabItem(names[i])) { tab = i; ImGui::EndTabItem(); }
      ImGui::EndTabBar();
      ImGui::BeginChild("l", {0, 0}, ImGuiChildFlags_Borders);
      if (tab == 0) {
        const float z = 84 * ui_;
        const int cols = std::max(1, int(ImGui::GetContentRegionAvail().x / (z + 6 * ui_)));
        int col = 0;
        std::string pick;
        for (auto& [k, b] : t.blocks) {
          if (k.empty() || k[0] == '*' || b->entities.empty() || fromXref(k) || !fits(k)) continue;
          if (col++ % cols) ImGui::SameLine(0, 6 * ui_);
          if (blockTile(t, b, z)) pick = b->name;
        }
        if (!col) ImGui::TextDisabled("No blocks.");
        if (!pick.empty()) {
          if (!here.block(pick)) changeTables("Block from " + shown, [&](Tables& to) { Entity e; e.type = EType::Insert; e.block = pick; e.v = {{{0, 0}}}; adoptTables(to, t, {e}); });
          else print("This drawing has a block called \"" + pick + "\" already, so that one is used.");
          ses().str["insname"] = pick;
          run("INSERT;");
        }
      } else {
        // A name, and whether it is here already.
        auto row = [&](const std::string& n, bool have, std::uint32_t rgb, const std::function<void(Tables&)>& bring) {
          if (!fits(n) || n.empty()) return;
          ImGui::PushID(n.c_str());
          if (tab == 1) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled({p.x, p.y + 3 * ui_}, {p.x + 13 * ui_, p.y + 16 * ui_}, IM_COL32(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255, 255));
            ImGui::Dummy({15 * ui_, 1});
            ImGui::SameLine();
          }
          ImGui::BeginDisabled(have);
          if (ImGui::Selectable(n.c_str())) { changeTables(n + " from " + shown, bring); print("\"" + n + "\" is in this drawing now."); }
          ImGui::EndDisabled();
          if (have) { ImGui::SameLine(ImGui::GetContentRegionMax().x - 90 * ui_); ImGui::TextDisabled("here"); }
          ImGui::PopID();
        };
        auto type = [&](Tables& to, const std::string& n) { if (!to.linetype(n)) if (auto* l = t.linetype(n)) to.linetypes.push_back(*l); };
        auto style = [&](Tables& to, const std::string& n) { if (!to.textStyleDef(n)) if (auto* l = t.textStyleDef(n)) to.textStyles.push_back(*l); };
        const Tables now = here;
        if (tab == 1) for (auto& l : t.layers) row(l.name, now.layer(l.name), l.trueColor ? *l.trueColor : indexColor(l.color), [&](Tables& to) { to.layers.push_back(l); type(to, l.linetype); });
        if (tab == 2) for (auto& l : t.linetypes) row(l.name, now.linetype(l.name), 0, [&](Tables& to) { to.linetypes.push_back(l); });
        if (tab == 3) for (auto& l : t.textStyles) row(l.name, now.textStyleDef(l.name), 0, [&](Tables& to) { to.textStyles.push_back(l); });
        if (tab == 4) for (auto& l : t.dimStyles) {
          const bool have = std::any_of(now.dimStyles.begin(), now.dimStyles.end(), [&](auto& q) { return sameName(q.name, l.name); });
          row(l.name, have, 0, [&](Tables& to) { to.dimStyles.push_back(l); style(to, l.textStyle); });
        }
      }
      ImGui::EndChild();
    }
  }
  ImGui::End();
}

// TOOLPALETTES: this drawing's blocks and the hatch patterns, ready to click.
void DraftUi::toolPalettes() {
  if (!palettes_) return;
  ImGui::SetNextWindowPos({areaPos_.x + areaSize_.x - 12 * ui_, areaPos_.y + 12 * ui_}, ImGuiCond_Appearing, {1, 0});
  ImGui::SetNextWindowSize({220 * ui_, 460 * ui_}, ImGuiCond_Appearing);
  if (ImGui::Begin("Tool Palettes", &palettes_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
    if (ImGui::BeginTabBar("t")) {
      if (ImGui::BeginTabItem("Blocks")) {
        ImGui::BeginChild("b");
        const float z = 60 * ui_;
        const int cols = std::max(1, int(ImGui::GetContentRegionAvail().x / (z + 6 * ui_)));
        int col = 0;
        std::string pick;
        for (auto& [k, b] : d().db.tables().blocks) {
          if (k.empty() || k[0] == '*' || b->entities.empty() || fromXref(k)) continue;
          if (col++ % cols) ImGui::SameLine(0, 6 * ui_);
          if (blockTile(d().db.tables(), b, z)) pick = b->name;
        }
        if (!col) ImGui::TextWrapped("This drawing has no blocks yet.");
        ImGui::EndChild();
        if (!pick.empty()) { ses().str["insname"] = pick; run("INSERT;"); }
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Hatches")) {
        ImGui::BeginChild("h");
        const std::string now = ses().str.count("hpname") ? ses().str["hpname"] : "ANSI31";
        std::string pick;
        for (auto& p : hatchPatterns()) {
          const ImVec2 at = ImGui::GetCursorScreenPos();
          const float z = 34 * ui_;
          ImGui::PushID(p.name.c_str());
          if (ImGui::InvisibleButton("p", {std::max(1.f, ImGui::GetContentRegionAvail().x), z + 2 * ui_})) pick = p.name;
          auto* dl = ImGui::GetWindowDrawList();
          if (ImGui::IsItemHovered()) dl->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(70, 82, 98, 255), 3 * ui_);
          if (ImGui::IsItemVisible()) {
            hatchTile(dl, at, z, p);
            dl->AddRect(at, {at.x + z, at.y + z}, sameName(p.name, now) ? kAccent : IM_COL32(90, 98, 110, 255));
            dl->AddText({at.x + z + 8 * ui_, at.y + z / 2 - ImGui::GetTextLineHeight() / 2}, IM_COL32(222, 227, 233, 255), p.name.c_str());
          }
          ImGui::PopID();
        }
        ImGui::EndChild();
        if (!pick.empty()) { ses().str["hpname"] = pick; run("HATCH"); }
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
}

// ---- PDF pages ----
void DraftUi::choosePdf(std::string file, bool objects) {
  if (file.empty()) file = openFileDialog(objects ? "Which PDF?" : "Attach a PDF", {{"PDF files", {"pdf"}}});
  if (file.empty()) return;
  pdf_.pages = pdfPages(file);
  if (pdf_.pages.empty()) return;
  pdf_.file = file;
  pdf_.page = 1;
  pdf_.objects = objects;
  if (!objects && pdf_.pages.size() == 1) attachPdf(file, 1);
  else pdf_.open = true;
}
void DraftUi::pdfWindow() {
  if (!pdf_.open) return;
  if (beginWindow(pdf_.objects ? "Turn a PDF into objects" : "Attach a PDF", &pdf_.open, {380, pdf_.objects ? 430.f : 320.f}, ui_)) {
    ImGui::TextUnformatted(fileName(pdf_.file).c_str());
    const float below = (pdf_.objects ? 158.f : 34.f) * ui_;
    if (ImGui::BeginChild("pages", {0, -below}, ImGuiChildFlags_Borders)) for (std::size_t i = 0; i < pdf_.pages.size(); ++i) {
      const auto [w, h] = pdf_.pages[i];
      const std::string name = "Page " + std::to_string(i + 1) + "     " + std::to_string(int(w * 25.4 + 0.5)) + " x " + std::to_string(int(h * 25.4 + 0.5)) + " mm";
      if (ImGui::Selectable(name.c_str(), pdf_.page == int(i) + 1, ImGuiSelectableFlags_AllowDoubleClick)) pdf_.page = int(i) + 1;
    }
    ImGui::EndChild();
    if (pdf_.objects) {
      ImGui::Checkbox("Lines", &pdf_.want.lines);
      ImGui::SameLine(130 * ui_);
      ImGui::Checkbox("Filled areas", &pdf_.want.fills);
      ImGui::Checkbox("Texts", &pdf_.want.texts);
      ImGui::SameLine(130 * ui_);
      ImGui::Checkbox("Pictures", &pdf_.want.pictures);
      ImGui::Checkbox("All on the current layer", &pdf_.want.oneLayer);
      ImGui::TextDisabled("Scans have no lines or texts, only a picture.");
    }
    if (ImGui::Button(pdf_.objects ? "Place" : "Attach", {110 * ui_, 0})) {
      pdf_.open = false;
      if (!pdf_.objects) attachPdf(pdf_.file, pdf_.page);
      else if (auto c = pdfObjects(pdf_.file, pdf_.page, pdf_.want); c && !c->entities.empty()) { ses().brought = c; run("-PDFIMPORT"); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110 * ui_, 0})) pdf_.open = false;
  }
  ImGui::End();
}
// An attached page turned into objects where it lies.
void DraftUi::pdfInPlace(Id id, bool keep) {
  const Entity* e = d().db.get(id);
  auto* b = e && e->type == EType::Insert ? d().db.tables().block(e->block) : nullptr;
  auto page = b ? pdfPage(findFile(b->path, d().folder)) : std::nullopt;
  if (!page) { print("The PDF file was not found."); return; }
  const Entity at = *e;
  auto c = pdfObjects(page->first, page->second, PdfWants{});
  if (!c || c->entities.empty()) return;
  const Xform m = Xform::move(at.p()) * Xform::rotate({}, at.rotation) * Xform::scale({}, at.sx, at.sy);
  edit("PDFIMPORT", [&] {
    putPage(d().db, *c, m, std::fabs(at.sx));
    if (!keep) d().db.erase(id);
  });
  print(std::to_string(c->entities.size()) + " objects made from the PDF.");
}

// COMPARE: both drawings in a new tab.
void DraftUi::compareWith() {
  const std::string p = openFileDialog("Compare this drawing with", {{"Drawings", {"dwg", "dxf", "akd"}}});
  if (p.empty()) return;
  MemDb b;
  std::string notes;
  if (!readFile(p, b, notes)) { print("Could not read " + fileName(p) + ". " + notes); return; }
  auto k = std::make_unique<Drawing>([this](const std::string& s) { print(s); });
  const auto [here, there] = compareDrawings(k->db, d().db, b);
  k->name = d().name + " and " + fileName(p);
  k->folder = d().folder;
  k->saved = k->db.change();
  docs_.push_back(std::move(k));
  cur_ = int(docs_.size()) - 1;
  hot_.clear();
  if (!here && !there) print("The two drawings show the same.");
  else print("Red: " + std::to_string(here) + " only in this drawing. Green: " + std::to_string(there) + " only in " + fileName(p) + ". Yellow boxes show where. Both drawings stay as they are.");
}

// A list as a file for a spreadsheet, or recorded steps as a script.
void DraftUi::keepText(const std::string& text, bool script) {
  using Filters = std::vector<FileFilter>;
  std::string p = script ? saveFileDialog("Keep the steps as", Filters{{"Script", {"scr"}}}, "steps.scr") : saveFileDialog("Save the list", Filters{{"Spreadsheet list", {"csv"}}}, "list.csv");
  if (p.empty()) return;
  const std::string ext = script ? ".scr" : ".csv";       // never in place of a drawing
  if (p.size() < 4 || !sameName(p.substr(p.size() - 4), ext)) p += ext;
  std::string out = text;
  if (!script) {
    out = "\xEF\xBB\xBF";                                  // so spreadsheets read the letters right
    std::string cell;
    auto put = [&] {
      if (cell.find_first_of(",\"\n") != std::string::npos) { std::string q = "\""; for (char c : cell) { q += c; if (c == '"') q += c; } cell = q + "\""; }
      out += cell;
      cell.clear();
    };
    for (char c : text) if (c == '\t') put(), out += ','; else if (c == '\n') put(), out += "\r\n"; else cell += c;
    put();
  }
  std::ofstream f(u8(p), std::ios::binary);
  f.write(out.data(), std::streamsize(out.size()));
  print(f.flush() ? "Saved " + fileName(p) + "." : "Could not save " + fileName(p) + ".");
}

}  // namespace ak::app
