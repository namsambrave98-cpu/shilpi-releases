// Furniture and fixture families made in 3D. A family is a Design Studio block, which keeps the exact shape in
// the file, and a part of the same name in the BIM library, which holds its triangles.
#pragma once

#include <akriti/document.hpp>
#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

// Adds MakeFamily, EditFamily and PlaceFamily (once). registerLapinCommands does it.
void registerFamilyCommands();

// Makes the BIM library hold every family of the document as it is now. Parts that already match are
// left alone, and nothing is ever removed. The document is not changed. Never throws; returns what
// could not be done.
std::vector<std::string> syncFamilies(LapinEngine& lapin, const Document& doc);
// syncFamilies, only when the blocks or the model have changed since the last time (for the BIM screen).
std::vector<std::string> refreshFamilies(LapinEngine& lapin, const Document& doc);

// The IFC class of a block that is a family, else empty.
std::string familyClass(const BlockDef& block);
// What a family sends to the BIM library, as JSON: {ifcClass, params, bodies} and "symbol", the items of
// its 2D symbol (empty: none). Empty when the block holds nothing with a volume.
std::string familyDefinition(const Document& doc, int block);

}  // namespace ak::link
