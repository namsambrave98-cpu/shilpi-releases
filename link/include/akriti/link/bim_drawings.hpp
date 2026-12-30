// 2D and BIM both ways: drawing layers become walls, floors, columns and more (LayersToBim), and
// Lapin's own plan of each floor comes back as the locked background of the 2D screen (BimPlans,
// and by itself on leaving the BIM screen).
#pragma once

#include <akriti/link/lapin.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ak::link {

// What a layer can become: the key LayersToBim takes, and what the person reads.
const std::vector<std::pair<std::string, std::string>>& bimLayerTargets();
// The key for a word ("Wall", "slabs", "none"); empty when there is no such target.
std::string bimLayerTarget(const std::string& word);

// "A-WALL:walls, A-FLOOR:floor" as (layer, target). A layer's own "::" stays in its name.
// Throws std::runtime_error saying what is wrong with it.
std::vector<std::pair<std::string, std::string>> readLayerChoices(const std::string& text);

// The choices of earlier runs, by layer name in lower case, kept on this computer.
std::map<std::string, std::string> rememberedLayerChoices();
void rememberLayerChoices(const std::vector<std::pair<std::string, std::string>>& choices);

// Lapin's plan of every floor on its locked layer in `doc`; the number of floors that changed.
int refreshBimPlans(LapinEngine& engine, Document& doc);
// The same plans for the next bim::showModel to draw, which is then spared cutting every solid of the building.
void offerBimPlans(LapinEngine& engine);

// Adds LayersToBim, LayersToBimCount and BimPlans, and the refresh of the plans on leaving BIM (once).
void registerBimDrawingCommands();

}  // namespace ak::link
