// Akriti core: the BIM persona — levels, building elements and IFC export.
//
// Objects carry IFC meaning in their BimComponent (class, level, material,
// properties). Levels (name and elevation) are kept in the document note
// "akriti.levels" so they save, open and undo with the model.
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <string>
#include <vector>

namespace ak::bim {

struct Level {
  std::string name;
  double elevation = 0;  // mm
};

std::vector<Level> levels(const Document& doc);  // sorted by elevation; never empty
void setLevel(Document& doc, const std::string& name, double elevation);
bool removeLevel(Document& doc, const std::string& name);
std::string currentLevel(const Document& doc);
void setCurrentLevel(Document& doc, const std::string& name);
double elevationOf(const Document& doc, const std::string& level);

// The IFC classes Akriti writes as themselves; anything else is written as
// IfcBuildingElementProxy with the class name as its object type.
std::vector<std::string> ifcClasses();

// A 22-character IFC GlobalId (compressed GUID) from 128 bits.
std::string compressGuid(std::uint64_t hi, std::uint64_t lo);

// Write an IFC4 file (Reference View style: triangulated bodies). Exports every
// visible solid, surface and mesh, or only `ids` when given. Throws on failure.
struct IfcReport {
  int elements = 0;
  int storeys = 0;
};
IfcReport exportIfc(const Document& doc, const std::string& path, const std::vector<ObjectId>& ids = {});

}  // namespace ak::bim
