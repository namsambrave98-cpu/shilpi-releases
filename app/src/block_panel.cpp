// The block manager, the window that asks which block to insert, and the bar shown while a
// block is edited in place.
#include "app.hpp"
#include "file_dialog.hpp"

#include <akriti/blocks.hpp>
#include <akriti/io.hpp>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <filesystem>

namespace ak::app {

namespace {
std::string inQuotes(const std::string& s) { return "\"" + s + "\""; }
}  // namespace

bool App::blockCommand(const std::string& line) {
  std::string head = line.substr(0, line.find(' '));
  std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (head == "blockmanager") return showBlocks_ = true;
  if (head == "insert" || head == "insertblock" || head == "i") {
    if (line.find(' ') != std::string::npos || scripted_) return false;   // with a name it runs straight away
    return askInsert_ = true;
  }
  return false;
}

void App::blockWindows() {
  const float u = uiPx();
  auto attempt = [&](const std::function<void()>& f) {
    try {
      f();
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  auto fromFile = [&] {
    std::vector<FileFilter> f{{"Models", {}}};
    for (auto& e : io::importExtensions()) f[0].extensions.push_back(e);
    return openFileDialog("Insert a file as a block", f);
  };
  static std::string sel;
  const auto all = blocks::sorted(doc_);
  if (std::none_of(all.begin(), all.end(), [&](auto& b) { return b->name == sel; })) sel = all.empty() ? "" : all.front()->name;

  if (askInsert_) {
    ImGui::SetNextWindowSize({320 * u, 340 * u}, ImGuiCond_FirstUseEver);
    if (!views_.empty()) ImGui::SetNextWindowPos({views_[0].pos.x + 40 * u, views_[0].pos.y + 40 * u}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Insert", &askInsert_, ImGuiWindowFlags_NoCollapse)) {
      static bool link = false;
      static int as = 0;
      static float scale = 1, turn = 0;
      std::string go;
      ImGui::BeginChild("which", {0, -(ImGui::GetFrameHeightWithSpacing() * 4 + 6 * u)}, ImGuiChildFlags_Borders);
      if (all.empty()) ImGui::TextWrapped("No blocks yet. Block makes one from picked objects, or insert a file.");
      for (auto& b : all)
        if (ImGui::Selectable((b->name + "##" + std::to_string(b->id)).c_str(), b->name == sel, ImGuiSelectableFlags_AllowDoubleClick)) {
          sel = b->name;
          if (ImGui::IsMouseDoubleClicked(0)) go = inQuotes(sel);
        }
      ImGui::EndChild();
      ImGui::SetNextItemWidth(80 * u);
      ImGui::InputFloat("Scale", &scale, 0, 0, "%.4g");
      ImGui::SameLine();
      ImGui::SetNextItemWidth(80 * u);
      ImGui::InputFloat("Rotation", &turn, 0, 0, "%.4g");
      ImGui::SetNextItemWidth(120 * u);
      ImGui::Combo("Insert as", &as, "Block\0Group\0Objects\0");
      ImGui::Checkbox("Keep files linked", &link);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("A linked file can be read again from the block manager after it changes");
      ImGui::BeginDisabled(sel.empty());
      if (ImGui::Button("Insert")) go = inQuotes(sel);
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("File..."))
        if (auto p = fromFile(); !p.empty()) go = (link ? "LinkFile=Yes " : "LinkFile=No ") + inQuotes(p);
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) askInsert_ = false;
      if (!go.empty()) {
        askInsert_ = false;
        static const char* kinds[] = {"Block", "Group", "Objects"};
        char more[96];
        std::snprintf(more, sizeof more, " Scale=%.9g Rotation=%.9g As=%s", scale > 0 || scale < 0 ? double(scale) : 1.0, double(turn), kinds[as]);
        attempt([&] {
          session_.start("Insert");
          session_.feedText(go);
          if (session_.status() == CommandSession::Status::Collecting) session_.feedText(more);
        });
        focusInput_ = true;
      }
    }
    ImGui::End();
  }

  if (showBlocks_) {
    ImGui::SetNextWindowSize({560 * u, 380 * u}, ImGuiCond_FirstUseEver);
    if (!views_.empty()) ImGui::SetNextWindowPos({views_[0].pos.x + 60 * u, views_[0].pos.y + 40 * u}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Block manager", &showBlocks_)) {
      ImGui::BeginChild("list", {-170 * u, 0});
      if (ImGui::BeginTable("blocks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2);
        ImGui::TableSetupColumn("Uses", ImGuiTableColumnFlags_WidthStretch, 0.7f);
        ImGui::TableSetupColumn("Objects", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableHeadersRow();
        for (auto& b : all) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          if (ImGui::Selectable((b->name + "##" + std::to_string(b->id)).c_str(), b->name == sel, ImGuiSelectableFlags_SpanAllColumns)) sel = b->name;
          ImGui::TableNextColumn();
          const int inside = blocks::nestedUses(doc_, b->id);
          ImGui::Text("%zu%s", blocks::uses(doc_, b->id).size(), inside ? (" + " + std::to_string(inside)).c_str() : "");
          if (inside && ImGui::IsItemHovered()) ImGui::SetTooltip("The second number counts uses inside other blocks");
          ImGui::TableNextColumn();
          ImGui::Text("%zu", b->objects.size());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(std::filesystem::path(b->file).filename().string().c_str());
          if (!b->file.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", b->file.c_str());
        }
        ImGui::EndTable();
      }
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("side");
      auto def = blocks::find(doc_, sel);
      ImGui::BeginDisabled(!def);
      const ImVec2 wide{-1, 0};
      if (ImGui::Button("Insert", wide)) attempt([&] { session_.start("Insert " + inQuotes(sel)), focusInput_ = true; });
      if (ImGui::Button("Select its uses", wide)) runCommandLine("SelBlockInstanceNamed " + inQuotes(sel));
      const bool used = def && !blocks::uses(doc_, def->id).empty();
      ImGui::BeginDisabled(!used || !def->file.empty() || doc_.state().blockEdit);
      if (ImGui::Button("Edit in place", wide)) runCommandLine("BlockEdit #" + std::to_string(blocks::uses(doc_, def->id).front()));
      ImGui::EndDisabled();
      if (ImGui::Button("Duplicate", wide)) runCommandLine("DuplicateBlock " + inQuotes(sel)), focusInput_ = true;   // asks for the name
      if (ImGui::Button("Export to a file...", wide)) runCommandLine("ExportBlock " + inQuotes(sel)), focusInput_ = true;   // asks for the file
      if (def && !def->file.empty() && ImGui::Button("Read its file again", wide)) attempt([&] { blocks::update(doc_, def->id); });
      if (ImGui::Button("Delete", wide)) {
        if (used) ImGui::OpenPopup("delete block");
        else runCommandLine("DeleteBlock " + inQuotes(sel));
      }
      if (ImGui::BeginPopup("delete block")) {
        ImGui::Text("Delete %s and its %zu uses?", sel.c_str(), blocks::uses(doc_, def->id).size());
        if (ImGui::Button("Delete")) runCommandLine("DeleteBlock " + inQuotes(sel)), ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Keep")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
      }
      ImGui::EndDisabled();
      def = blocks::find(doc_, sel);
      if (def) {
        ImGui::Separator();
        std::string name = def->name, about = def->description, url = def->url;
        ImGui::TextDisabled("Name");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##name", &name, ImGuiInputTextFlags_EnterReturnsTrue))
          attempt([&] { blocks::edit(doc_, def->id, [&](BlockDef& d) { d.name = name; }), sel = name; });
        ImGui::TextDisabled("Description");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##about", &about, ImGuiInputTextFlags_EnterReturnsTrue)) attempt([&] { blocks::edit(doc_, def->id, [&](BlockDef& d) { d.description = about; }); });
        ImGui::TextDisabled("Web address");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##url", &url, ImGuiInputTextFlags_EnterReturnsTrue)) attempt([&] { blocks::edit(doc_, def->id, [&](BlockDef& d) { d.url = url; }); });
      }
      ImGui::Separator();
      if (ImGui::Button("Insert a file...", wide)) askInsert_ = true;
      if (ImGui::Button("Delete unused", wide)) runCommandLine("Purge Layers=No Materials=No AnnotationStyles=No Linetypes=No HatchPatterns=No Accept");
      ImGui::EndChild();
    }
    ImGui::End();
  }

  if (const auto& e = doc_.state().blockEdit; e && !views_.empty()) {
    auto def = blocks::find(doc_, e->block);
    const ViewPanel& v = views_[std::size_t(maximized_ >= 0 ? maximized_ : 0)];
    ImGui::SetNextWindowPos({v.pos.x + v.size.x / 2, v.pos.y + 6 * u}, ImGuiCond_Always, {0.5f, 0});
    if (ImGui::Begin("##blockedit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
      ImGui::AlignTextToFramePadding();
      ImGui::Text("Editing block %s", def ? def->name.c_str() : "");
      ImGui::SameLine();
      bool save = ImGui::Button("Save");
      ImGui::SameLine();
      bool drop = ImGui::Button("Cancel");
      ImGui::SameLine();
      ImGui::BeginDisabled(doc_.selection().empty());
      if (ImGui::Button("Take selected out")) runCommandLine("RemoveFromBlock"), focusInput_ = true;
      ImGui::EndDisabled();
      if (save || drop) runCommandLine(save ? "BlockEditEnd Save" : "BlockEditEnd Cancel");
    }
    ImGui::End();
  }
}

// The use of a block picked in the model: what it is and how it sits.
void App::blockProperties(const Object& o) {
  auto def = blocks::find(doc_, o.block->block);
  if (!def) return;
  ImGui::SeparatorText("Block");
  ImGui::Text("%s, %zu object%s", def->name.c_str(), def->objects.size(), def->objects.size() == 1 ? "" : "s");
  if (!def->description.empty()) ImGui::TextWrapped("%s", def->description.c_str());
  if (!def->url.empty()) ImGui::TextWrapped("%s", def->url.c_str());
  const auto& a = o.block->at;
  auto len = [&](int c) { return Vec3{a[std::size_t(c)], a[std::size_t(c + 4)], a[std::size_t(c + 8)]}.length(); };
  ImGui::Text("Insertion point  %.3f, %.3f, %.3f", a[3], a[7], a[11]);
  ImGui::Text("Scale  %.4g, %.4g, %.4g%s", len(0), len(1), len(2), blocks::mirrored(a) ? ", mirrored" : "");
  if (ImGui::Button("Edit block")) runCommandLine("BlockEdit #" + std::to_string(o.id));
  ImGui::SameLine();
  if (ImGui::Button("Block manager")) showBlocks_ = true;
}

}  // namespace ak::app
