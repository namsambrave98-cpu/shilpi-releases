// The sheets of the BIM model in a Lapin engine, for Design Studio's one print list. Lapin draws each
// sheet and hands it over as a PDF.
#pragma once

#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

struct BimSheet {
  std::string id, number, name;
  std::string paper;   // "A1 landscape"; empty when the sheet does not say
};

// In the order of their numbers. Throws std::runtime_error.
std::vector<BimSheet> bimSheets(LapinEngine& engine);

// The colours a sheet prints in: as each sheet says, greys, or black lines.
enum class BimColour { AsSheet, Greys, Black };
// One sheet as the bytes of a PDF. `folder` is a folder for the file on its way. Throws std::runtime_error.
std::string bimSheetPdf(LapinEngine& engine, const std::string& id, const std::string& folder, BimColour colour = BimColour::AsSheet);

}  // namespace ak::link
