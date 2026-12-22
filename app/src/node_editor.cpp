#include "node_editor.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace ak::app {

using namespace graph;

namespace {

constexpr float kWidth = 190;
constexpr float kHeader = 24;
constexpr float kRow = 24;
constexpr float kCode = 96;

ImU32 categoryColour(const std::string& type) {
  const NodeType* t = NodeLibrary::instance().find(type);
  std::string c = t ? t->category : "";
  if (c == "Inputs") return IM_COL32(70, 110, 170, 255);
  if (c == "Maths") return IM_COL32(110, 90, 160, 255);
  if (c == "Curves") return IM_COL32(60, 140, 130, 255);
  if (c == "Solids") return IM_COL32(190, 110, 40, 255);
  if (c == "Solid tools") return IM_COL32(170, 80, 50, 255);
  if (c == "Transform") return IM_COL32(120, 130, 60, 255);
  if (c == "Scripting") return IM_COL32(60, 120, 60, 255);
  return IM_COL32(90, 90, 95, 255);
}

ImU32 portColour(PortType t) {
  switch (t) {
    case PortType::Number: return IM_COL32(120, 180, 255, 255);
    case PortType::Point: return IM_COL32(120, 230, 160, 255);
    case PortType::Shape: return IM_COL32(255, 170, 80, 255);
    case PortType::Text: return IM_COL32(230, 230, 120, 255);
    default: return IM_COL32(200, 200, 200, 255);
  }
}

}  // namespace

float NodeEditor::nodeHeight(const Node& n) const {
  std::size_t rows = std::max(g_.inputsOf(n).size(), g_.outputsOf(n).size());
  float h = kHeader + rows * kRow + 8;
  if (n.type == "Python") h += kCode + kRow + 4;
  if (!n.error.empty()) h += kRow;
  return h;
}

ImVec2 NodeEditor::portPos(const Node& n, bool output, int port) const {
  float x = origin_.x + pan_.x + float(n.x) + (output ? kWidth : 0);
  float y = origin_.y + pan_.y + float(n.y) + kHeader + kRow * (port + 0.5f);
  return {x, y};
}

void NodeEditor::addMenu(const ImVec2& at) {
  std::map<std::string, std::vector<const NodeType*>> byCat;
  for (auto* t : NodeLibrary::instance().all()) byCat[t->category].push_back(t);
  for (auto& [cat, types] : byCat) {
    if (ImGui::BeginMenu(cat.c_str())) {
      for (auto* t : types)
        if (ImGui::MenuItem(t->name.c_str())) {
          selected_ = g_.addNode(t->name, at.x - origin_.x - pan_.x, at.y - origin_.y - pan_.y);
        }
      ImGui::EndMenu();
    }
  }
}

void NodeEditor::draw(Document& doc) {
  ImGuiIO& io = ImGui::GetIO();
  origin_ = ImGui::GetCursorScreenPos();
  ImVec2 size = ImGui::GetContentRegionAvail();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(origin_, {origin_.x + size.x, origin_.y + size.y}, true);
  dl->AddRectFilled(origin_, {origin_.x + size.x, origin_.y + size.y}, IM_COL32(32, 34, 37, 255));
  // Background grid.
  for (float x = std::fmod(pan_.x, 32.f); x < size.x; x += 32)
    dl->AddLine({origin_.x + x, origin_.y}, {origin_.x + x, origin_.y + size.y}, IM_COL32(45, 47, 51, 255));
  for (float y = std::fmod(pan_.y, 32.f); y < size.y; y += 32)
    dl->AddLine({origin_.x, origin_.y + y}, {origin_.x + size.x, origin_.y + y}, IM_COL32(45, 47, 51, 255));

  // Canvas background catches panning and the add menu.
  ImGui::SetCursorScreenPos(origin_);
  ImGui::InvisibleButton("canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                             ImGuiButtonFlags_MouseButtonMiddle);
  bool canvasHovered = ImGui::IsItemHovered();
  if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
    pan_.x += io.MouseDelta.x;
    pan_.y += io.MouseDelta.y;
  }
  if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x == 0 &&
      ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y == 0) {
    menuAt_ = io.MousePos;
    ImGui::OpenPopup("addnode");
  }
  if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) selected_ = 0;

  // Links.
  for (auto& l : g_.links()) {
    const Node* a = g_.node(l.fromNode);
    const Node* b = g_.node(l.toNode);
    if (!a || !b) continue;
    ImVec2 p0 = portPos(*a, true, l.fromPort), p1 = portPos(*b, false, l.toPort);
    float dx = std::max(40.f, std::abs(p1.x - p0.x) * 0.5f);
    auto outs = g_.outputsOf(*a);
    ImU32 c = l.fromPort < (int)outs.size() ? portColour(outs[l.fromPort].type) : IM_COL32(200, 200, 200, 255);
    dl->AddBezierCubic(p0, {p0.x + dx, p0.y}, {p1.x - dx, p1.y}, p1, c, 2.5f);
  }

  // Nodes.
  std::uint64_t toDelete = 0;
  bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  std::uint64_t dropNode = 0;
  int dropPort = -1;
  std::vector<std::uint64_t> ids;
  for (auto& [id, n] : g_.nodes()) ids.push_back(id);
  for (auto id : ids) {
    Node* np = g_.node(id);
    if (!np) continue;
    Node& n = *np;
    ImGui::PushID(int(id));
    ImVec2 tl{origin_.x + pan_.x + float(n.x), origin_.y + pan_.y + float(n.y)};
    float h = nodeHeight(n);
    ImVec2 br{tl.x + kWidth, tl.y + h};
    bool sel = selected_ == id;
    dl->AddRectFilled(tl, br, IM_COL32(52, 55, 60, 245), 6);
    dl->AddRectFilled(tl, {br.x, tl.y + kHeader}, categoryColour(n.type), 6, ImDrawFlags_RoundCornersTop);
    dl->AddRect(tl, br, !n.error.empty() ? IM_COL32(230, 70, 60, 255) : sel ? IM_COL32(255, 200, 80, 255) : IM_COL32(20, 20, 22, 255),
                6, 0, sel ? 2.0f : 1.0f);
    dl->AddText({tl.x + 8, tl.y + 4}, IM_COL32(255, 255, 255, 255), n.label.c_str());

    // Header: drag to move, click to select.
    ImGui::SetCursorScreenPos(tl);
    ImGui::InvisibleButton("header", {kWidth - 44, kHeader});
    if (ImGui::IsItemClicked()) selected_ = id, dragNode_ = id;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      n.x += io.MouseDelta.x;
      n.y += io.MouseDelta.y;
    }
    // Bake toggle in the header.
    ImGui::SetCursorScreenPos({tl.x + kWidth - 40, tl.y + 3});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {2, 0});
    if (ImGui::SmallButton(n.bake ? "show" : "hide")) {
      n.bake = !n.bake;
      g_.markDirty(id);
    }
    ImGui::PopStyleVar();

    auto ins = g_.inputsOf(n);
    auto outs = g_.outputsOf(n);
    for (int i = 0; i < (int)ins.size(); ++i) {
      ImVec2 pp = portPos(n, false, i);
      bool linked = g_.linkInto(id, i) != nullptr;
      dl->AddCircleFilled(pp, 5, portColour(ins[i].type));
      // Port hit area.
      ImGui::SetCursorScreenPos({pp.x - 7, pp.y - 7});
      ImGui::InvisibleButton(("in" + std::to_string(i)).c_str(), {14, 14});
      if (ImGui::IsItemHovered() && released && linkFrom_) dropNode = id, dropPort = i;
      if (ImGui::IsItemClicked() && linked) {
        // Pull an existing link off this input to move it.
        const Link* l = g_.linkInto(id, i);
        linkFrom_ = l->fromNode;
        linkFromPort_ = l->fromPort;
        g_.disconnect(id, i);
      }
      ImGui::SetCursorScreenPos({pp.x + 9, pp.y - kRow / 2 + 3});
      // Leave room on the right for the output labels of the same row.
      ImGui::PushItemWidth(i < (int)outs.size() ? kWidth * 0.48f : kWidth * 0.82f);
      if (linked) {
        ImGui::TextUnformatted(ins[i].name.c_str());
      } else {
        Value v = n.params.count(i) ? n.params[i] : ins[i].defaultValue;
        if (ins[i].type == PortType::Number || (ins[i].type == PortType::Any && std::holds_alternative<double>(v.v))) {
          double d = v.number();
          std::string fmt = ins[i].name + " %.4g";
          if (ImGui::DragScalar("##n", ImGuiDataType_Double, &d, 1.0f, nullptr, nullptr, fmt.c_str())) g_.setParam(id, i, d);
        } else if (ins[i].type == PortType::Point) {
          Vec3 p = v.point();
          double xyz[3] = {p.x, p.y, p.z};
          if (ImGui::DragScalarN("##p", ImGuiDataType_Double, xyz, 3, 1.0f, nullptr, nullptr, "%.4g"))
            g_.setParam(id, i, Vec3{xyz[0], xyz[1], xyz[2]});
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s (x, y, z)", ins[i].name.c_str());
        } else if (ins[i].type == PortType::Text) {
          std::string s = v.text();
          if (ImGui::InputTextWithHint("##t", ins[i].name.c_str(), &s)) g_.setParam(id, i, s);
        } else {
          ImGui::TextDisabled("%s", ins[i].name.c_str());
        }
      }
      ImGui::PopItemWidth();
    }
    for (int o = 0; o < (int)outs.size(); ++o) {
      ImVec2 pp = portPos(n, true, o);
      dl->AddCircleFilled(pp, 5, portColour(outs[o].type));
      std::string label = outs[o].name;
      if (o < (int)n.outputs.size() && outs[o].type != PortType::Shape) label = n.outputs[o].describe() + "  " + label;
      ImVec2 ts = ImGui::CalcTextSize(label.c_str());
      dl->AddText({pp.x - 10 - ts.x, pp.y - ts.y / 2}, IM_COL32(220, 220, 220, 255), label.c_str());
      ImGui::SetCursorScreenPos({pp.x - 7, pp.y - 7});
      ImGui::InvisibleButton(("out" + std::to_string(o)).c_str(), {14, 14});
      if (ImGui::IsItemClicked()) linkFrom_ = id, linkFromPort_ = o;
      if (ImGui::IsItemHovered() && o < (int)n.outputs.size()) {
        // Trees list their branches, as Grasshopper's panel does (first 12 branches, 6 items each).
        std::string tip = n.outputs[o].describe();
        if (auto* t = std::get_if<graph::Tree>(&n.outputs[o].v)) {
          int shown = 0;
          for (auto& b : t->branches) {
            if (++shown > 12) {
              tip += "\n...";
              break;
            }
            tip += "\n" + graph::pathText(b.path) + "  " + std::to_string(b.items.size()) + ": ";
            for (std::size_t k = 0; k < b.items.size() && k < 6; ++k) tip += (k ? ", " : "") + b.items[k].describe();
            if (b.items.size() > 6) tip += ", ...";
          }
        }
        ImGui::SetTooltip("%s", tip.c_str());
      }
    }
    float y = tl.y + kHeader + kRow * std::max(ins.size(), outs.size()) + 4;
    if (n.type == "Python") {
      ImGui::SetCursorScreenPos({tl.x + 6, y});
      std::string code = n.code;
      if (ImGui::InputTextMultiline("##code", &code, {kWidth - 12, kCode}, ImGuiInputTextFlags_AllowTabInput))
        g_.setCode(id, code, n.scriptOutputs);
      ImGui::SetCursorScreenPos({tl.x + 6, y + kCode + 4});
      std::string outsText;
      for (auto& s : n.scriptOutputs) outsText += (outsText.empty() ? "" : ",") + s;
      ImGui::SetNextItemWidth(kWidth - 70);
      if (ImGui::InputText("outputs", &outsText, ImGuiInputTextFlags_EnterReturnsTrue)) {
        std::vector<std::string> names;
        std::stringstream ss(outsText);
        for (std::string s; std::getline(ss, s, ',');) {
          s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
          if (!s.empty()) names.push_back(s);
        }
        g_.setCode(id, n.code, names);
      }
      y += kCode + kRow + 4;
    }
    if (!n.error.empty()) {
      dl->AddText({tl.x + 8, y + 2}, IM_COL32(255, 120, 100, 255), n.error.substr(0, 28).c_str());
      ImGui::SetCursorScreenPos({tl.x, y});
      ImGui::InvisibleButton("err", {kWidth, kRow});
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", (n.error + "\n" + n.log).c_str());
    }
    if (sel && ImGui::IsKeyPressed(ImGuiKey_Delete) && !ImGui::GetIO().WantTextInput) toDelete = id;
    ImGui::PopID();
  }

  // Link being dragged.
  if (linkFrom_) {
    if (const Node* a = g_.node(linkFrom_)) {
      ImVec2 p0 = portPos(*a, true, linkFromPort_), p1 = io.MousePos;
      dl->AddBezierCubic(p0, {p0.x + 50, p0.y}, {p1.x - 50, p1.y}, p1, IM_COL32(255, 255, 255, 200), 2);
    }
    if (released) {
      if (dropNode) g_.connect(linkFrom_, linkFromPort_, dropNode, dropPort);
      linkFrom_ = 0;
    }
  }
  if (toDelete) {
    g_.removeNode(toDelete, &doc);
    selected_ = 0;
  }
  if (ImGui::BeginPopup("addnode")) {
    ImGui::TextDisabled("Add node");
    addMenu(menuAt_);
    ImGui::EndPopup();
  }
  if (g_.nodes().empty())
    dl->AddText({origin_.x + 20, origin_.y + 20}, IM_COL32(160, 160, 160, 255),
                "Right-click to add nodes. Drag from an output dot to an input dot to connect.");
  dl->PopClipRect();

  // Recompute whatever changed.
  if (g_.anyDirty()) g_.evaluate(&doc);
}

}  // namespace ak::app
