// Revit files into BIM mode. The reading is done by a program of its own, design-studio-rvt (tools/rvt):
// BIMCraft's reader writes the file as IFC, and Lapin, the BIM engine, takes that in. Pipes and
// ducts that arrive as shapes are then made runs of Lapin's MEP.
#pragma once

#include <string>
#include <vector>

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

// Revit libraries on this computer: folders of families (.rfa) and templates (.rte) that BIM lists in its
// own type lists and Place catalogue. Kept in the app's own settings folder, one folder a line, for every
// project; the files stay where they are, and one is read only when it is picked.
std::vector<std::string> revitLibraries();
// Adds or takes off a folder; returns what is wrong, empty when it went.
std::string addRevitLibrary(const std::string& folder);
std::string removeRevitLibrary(const std::string& folder);
// The libraries that Revit's own content setups put on this computer (Windows), not added yet. `root` is
// their parent, for a test; empty: where Autodesk puts them.
std::vector<std::string> foundRevitLibraries(const std::string& root = {});
// Tells the engine, and through it the BIM screen, which folders there are; what they hold, in a line each.
std::string tellRevitLibraries(link::LapinEngine& lapin);

// Adds the ImportRVT and RevitLibrary commands (once).
void registerRevitCommands();

}  // namespace ak::ai
