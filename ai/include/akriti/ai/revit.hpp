// Revit files into BIM mode. The reading is done by a program of its own, design-studio-rvt (tools/rvt):
// BIMCraft's reader writes the file as IFC, and Lapin, the BIM engine, takes that in. Pipes and
// ducts that arrive as shapes are then made runs of Lapin's MEP.
#pragma once

#include <string>

namespace ak::link {
class LapinEngine;
}

namespace ak::ai {

// The reader's full path; empty when it is not there. SHILPI_RVT names one.
std::string revitReader();

// Whether a path names a Revit family (.rfa), which the BIM engine reads itself (its module revitfamily).
bool isRevitFamily(const std::string& file);

// Adds what a Revit project (.rvt or .rte) holds to the model the engine has open. The file's levels
// replace the model's empty ones. A Revit family (.rfa) becomes a part of the model, not placed yet. Returns what to tell the person; throws std::runtime_error.
std::string importRevit(link::LapinEngine& lapin, const std::string& file);

// Adds the ImportRVT command (once).
void registerRevitCommands();

}  // namespace ak::ai
