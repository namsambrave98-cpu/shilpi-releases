#include "bim_library_panel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace ak::app {

void BimLibraryPanel::open(const std::string& folder) {
  folder_ = folder;
  items_ = link::libraryItems(folder);
  chosen_ = std::size_t(-1);
  said_.clear();
  shown_ = true;
  filter();
}

void BimLibraryPanel::demoSearch(const std::string& text) {
  std::snprintf(search_, sizeof search_, "%s", text.c_str());
  chosen_ = std::size_t(-1);
  said_.clear();
  filter();
}

void BimLibraryPanel::demoChoose(const std::string& part) {
  for (const auto& group : groups_)
    for (std::size_t i : group.second)
      if (items_[i].name.find(part) != std::string::npos) {
        chosen_ = i;
        std::fprintf(stderr, "demo: chose %s\n", items_[i].name.c_str());
        return;
      }
  std::fprintf(stderr, "demo: nothing named %s\n", part.c_str());
}

void BimLibraryPanel::filter() {
  groups_.clear();
  for (std::size_t i = 0; i < items_.size(); ++i) {
    if (!link::libraryMatches(items_[i], search_)) continue;
    const std::string& category = items_[i].category;
    auto at = std::find_if(groups_.begin(), groups_.end(), [&](const auto& g) { return g.first == category; });
    if (at == groups_.end()) at = groups_.insert(groups_.end(), {category, {}});
    at->second.push_back(i);
  }
}

BimLibraryPanel::Frame BimLibraryPanel::draw(const ImGuiViewport* vp, const std::function<std::string(const link::LibraryItem&)>& add) {
  Frame frame;
  if (!shown_) return frame;
  frame.width = std::min(ImGui::GetFontSize() * 22, vp->WorkSize.x / 2);
  ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x - frame.width, vp->WorkPos.y});
  ImGui::SetNextWindowSize({frame.width, vp->WorkSize.y});
  bool keep = true;
  bool place = demoPlace_;
  demoPlace_ = false;
  if (ImGui::Begin("Library##panel", &keep, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    frame.clicked = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##search", "Search the library", search_, sizeof search_)) filter();
    const float below = ImGui::GetFrameHeightWithSpacing() * 2 + ImGui::GetTextLineHeightWithSpacing() * 4;
    if (ImGui::BeginChild("##items", {0, -below})) {
      if (items_.empty()) ImGui::TextWrapped("Nothing could be read from the library. Install it again.");
      else if (groups_.empty()) ImGui::TextUnformatted("Nothing matches.");
      for (const auto& [category, members] : groups_) {
        const std::string header = category + " (" + std::to_string(members.size()) + ")###" + category;
        if (search_[0]) ImGui::SetNextItemOpen(true);
        if (!ImGui::CollapsingHeader(header.c_str())) continue;
        for (std::size_t i : members) {
          ImGui::PushID(int(i));
          if (ImGui::Selectable(items_[i].name.c_str(), chosen_ == i, ImGuiSelectableFlags_AllowDoubleClick)) {
            chosen_ = i;
            place = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
          }
          ImGui::PopID();
        }
      }
    }
    ImGui::EndChild();
    ImGui::Separator();
    const bool have = chosen_ < items_.size();
    if (have && !items_[chosen_].detail.empty()) ImGui::TextUnformatted(items_[chosen_].detail.c_str());
    ImGui::BeginDisabled(!have);
    const bool section = have && items_[chosen_].kind == link::LibraryItem::Kind::Profile;
    if (ImGui::Button(section ? "Add to project" : "Place")) place = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Update or remove...")) frame.manage = true;
    if (!said_.empty()) ImGui::TextWrapped("%s", said_.c_str());
  }
  ImGui::End();
  if (place && chosen_ < items_.size()) said_ = add(items_[chosen_]);
  if (!keep) shown_ = false;
  return frame;
}

}  // namespace ak::app
