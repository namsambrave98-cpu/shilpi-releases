// The drafting screen's "Layers to BIM" window (command LAYERSTOBIM): a list saying what each layer
// becomes, a count before anything is made, and the floor they go on.
#pragma once

#include <akriti/draft/db.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::app {

struct BimLayersHost {
  std::function<std::vector<std::string>()> floors;       // names, lowest first
  std::function<std::string()> floor;                     // the current one
  // Runs a model command on the drawing's model (changes carried over both ways); what it said.
  std::function<std::string(const std::string&)> run;
};

// Also adds the LayersToBim and BimPlans commands and the drafting command LAYERSTOBIM.
void setBimLayersHost(BimLayersHost host);

// The window, when it is open. `k`: the screen's scale.
void bimLayersWindow(const draft::MemDb& db, float k);

// Temporary, for pictures only.
void bimLayersDemo(const std::string& what);

}  // namespace ak::app
