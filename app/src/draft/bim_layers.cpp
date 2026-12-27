// The list saying what each layer of the drawing becomes in BIM. The work is the model command
// LayersToBim (link/src/bim_drawings.cpp); this is only the list, the counts and two buttons.
#include "bim_layers.hpp"

#include "ui.hpp"

#include <akriti/link/bim_drawings.hpp>

#include <akriti/draft/engine.hpp>
#include <akriti/draft/entity.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace ak::app {
namespace {

using draft::EType;

BimLayersHost gHost;
bool gOpen = false;
bool gFresh = true;                         // just opened: take up the choices used before
std::map<std::string, std::string> gChoice;  // by drawing layer
std::string gFloor, gSaid;

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

// The drawing's layer as the model names it.
std::string modelName(const std::string& layer) {
  if (layer == "0") return "Default";
  std::string out;
  for (char c : layer)
    if (c == '$') out += "::";
    else out += c;
  return out;
}

struct Row {
  int curves = 0, closed = 0, other = 0;
  std::map<std::string, int> blocks;
};

std::map<std::string, Row> countLayers(const draft::MemDb& db) {
  std::map<std::string, Row> rows;
  for (auto id : db.orderOf("")) {
    const draft::Entity* e = db.get(id);
    if (!e || db.hidden.count(id) || e->props.layer.rfind("BIM plan", 0) == 0) continue;
    Row& r = rows[e->props.layer];
    switch (e->type) {
      case EType::Line:
      case EType::Arc:
      case EType::Spline: ++r.curves, r.closed += e->closed; break;
      case EType::Circle: ++r.curves, ++r.closed; break;
      case EType::Ellipse: ++r.curves, r.closed += std::fabs(e->a1 - e->a0 - 2 * draft::kPi) < 1e-9; break;
      case EType::Polyline: ++r.curves, r.closed += e->closed; break;
      case EType::Insert: ++r.blocks[e->block]; break;
      default: ++r.other;
    }
  }
  return rows;
}

std::string label(const std::string& target) {
  for (auto& [key, text] : link::bimLayerTargets())
    if (key == target) return text;
  return "Nothing";
}

void run(const std::string& command) {
  std::string map;
  int left = 0;
  for (auto& [layer, target] : gChoice) {
    if (target == "nothing") continue;
    const std::string name = modelName(layer);
    if (name.find_first_of(",;\"") != std::string::npos) {
      ++left;
      continue;
    }
    map += (map.empty() ? "" : ",") + name + ":" + target;
  }
  if (map.empty()) {
    gSaid = "Choose what at least one layer becomes.";
    return;
  }
  gSaid = gHost.run(command + " \"" + map + "\" \"" + gFloor + "\"");
  if (left) gSaid += "\nLayers with a comma or quote in their name were left out; rename them.";
}

}  // namespace

void setBimLayersHost(BimLayersHost host) {
  gHost = std::move(host);
  link::registerBimDrawingCommands();
  draft::Command c;
  c.name = "LAYERSTOBIM";
  c.aliases = {"L2B"};
  c.group = "BIM";
  c.help = "Say what each layer becomes in BIM: walls, floors, columns and more";
  c.edits = false;
  c.run = [](draft::Session&) -> draft::Task<void> {
    gOpen = true, gFresh = true, gSaid.clear();
    co_return;
  };
  // add(), not put(): only add() makes the short form L2B work.
  if (!draft::Commands::instance().find("LAYERSTOBIM")) draft::Commands::instance().add(std::move(c));
}

void bimLayersDemo(const std::string& what) {
  if (what == "count") run("LayersToBimCount");
  else if (what == "make") run("LayersToBim");
  else gOpen = false;
}

void bimLayersWindow(const draft::MemDb& db, float k) {
  if (!gOpen || !gHost.run) return;
  const auto rows = countLayers(db);
  if (gFresh) {
    gFresh = false;
    gChoice.clear();
    const auto kept = link::rememberedLayerChoices();
    for (auto& [layer, row] : rows)
      if (const auto found = kept.find(lower(modelName(layer))); found != kept.end()) gChoice[layer] = found->second;
    gFloor = gHost.floor ? gHost.floor() : std::string();
  }
  if (beginWindow("Layers to BIM", &gOpen, {560, 440}, k)) {
    ImGui::TextUnformatted("Say what each layer becomes. Count first; nothing is made until you press Make.");
    const std::vector<std::string> floors = gHost.floors ? gHost.floors() : std::vector<std::string>();
    ImGui::SetNextItemWidth(220 * k);
    if (ImGui::BeginCombo("Floor", gFloor.c_str())) {
      for (auto& f : floors)
        if (ImGui::Selectable(f.c_str(), f == gFloor)) gFloor = f;
      ImGui::EndCombo();
    }
    std::string blocks;
    if (ImGui::BeginTable("layers", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
                          {0, -130 * k})) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthStretch, 2);
      ImGui::TableSetupColumn("Lines", ImGuiTableColumnFlags_WidthFixed, 45 * k);
      ImGui::TableSetupColumn("Closed", ImGuiTableColumnFlags_WidthFixed, 50 * k);
      ImGui::TableSetupColumn("Blocks", ImGuiTableColumnFlags_WidthFixed, 50 * k);
      ImGui::TableSetupColumn("Becomes", ImGuiTableColumnFlags_WidthStretch, 1.4f);
      ImGui::TableHeadersRow();
      for (auto& [layer, row] : rows) {
        int count = 0;
        for (auto& [name, n] : row.blocks) count += n, blocks += (blocks.empty() ? "" : ", ") + name + " x " + std::to_string(n) + " (" + layer + ")";
        ImGui::PushID(layer.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(layer.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%d", row.curves);
        ImGui::TableNextColumn();
        ImGui::Text("%d", row.closed);
        ImGui::TableNextColumn();
        ImGui::Text("%d", count);
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!row.curves);
        ImGui::SetNextItemWidth(-1);
        auto& choice = gChoice.try_emplace(layer, "nothing").first->second;
        if (ImGui::BeginCombo("##becomes", label(row.curves ? choice : "nothing").c_str())) {
          for (auto& [key, text] : link::bimLayerTargets())
            if (ImGui::Selectable(text.c_str(), key == choice)) choice = key;
          ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (!blocks.empty()) ImGui::TextWrapped("Blocks are counted, not converted: %s", blocks.c_str());
    if (ImGui::Button("Count", {100 * k, 0})) run("LayersToBimCount");
    ImGui::SameLine();
    if (ImGui::Button("Make", {100 * k, 0})) run("LayersToBim");
    ImGui::SameLine();
    ImGui::TextDisabled("Open the BIM screen once first.");
    if (!gSaid.empty()) {
      ImGui::BeginChild("said", {0, 0});
      ImGui::TextWrapped("%s", gSaid.c_str());
      ImGui::EndChild();
    }
  }
  ImGui::End();
}

}  // namespace ak::app
