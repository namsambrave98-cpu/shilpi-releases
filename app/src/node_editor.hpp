// A node canvas for the parametric graph, drawn with Dear ImGui.
#pragma once

#include <akriti/graph.hpp>

#include <imgui.h>

#include <cstdint>
#include <string>

namespace ak::app {

class NodeEditor {
 public:
  explicit NodeEditor(graph::Graph& g) : g_(g) {}
  // Draw the canvas into the current window's remaining space.
  void draw(Document& doc);

 private:
  ImVec2 portPos(const graph::Node& n, bool output, int port) const;
  float nodeHeight(const graph::Node& n) const;
  void addMenu(const ImVec2& at);

  graph::Graph& g_;
  ImVec2 origin_{0, 0};   // screen position of canvas (0,0)
  ImVec2 pan_{40, 40};
  std::uint64_t selected_ = 0;
  std::uint64_t dragNode_ = 0;
  // A link being dragged from an output port.
  std::uint64_t linkFrom_ = 0;
  int linkFromPort_ = 0;
  ImVec2 menuAt_{0, 0};
  float scale_ = 1.0f;
};

}  // namespace ak::app
