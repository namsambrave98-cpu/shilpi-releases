// Door and window families (plan task G): families that cut their own opening. A family keeps the solid
// it cuts with on the layer "Family opening"; in BIM it becomes a cutter body of the family's part. Each
// copy placed is grouped with the walls it stands in and told to cut them (Lapin's cutter bodies), so the
// wall opens and closes with it as it is placed, moved along the wall or deleted.
#pragma once

#include <akriti/document.hpp>
#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

inline constexpr const char* kOpeningLayer = "Family opening";
// Parameters written in BIM: on each placed door or window, and on its part.
inline constexpr const char* kFamilyParam = "Design Studio family";
inline constexpr const char* kOldFamilyParam = "Shilpi family";  // models from before the rename
inline constexpr const char* kOpeningWidth = "OpeningWidth";
inline constexpr const char* kOpeningHeight = "OpeningHeight";
// The schedule made in BIM for doors and windows, families included.
inline constexpr const char* kOpeningSchedule = "Doors and windows, with families";

bool cutsWalls(const std::string& ifcClass);                     // a door's or a window's
bool isOpening(const Document& doc, const Object& member);       // on the opening layer
LayerId openingLayer(Document& doc);                             // made, and off, when it is not there
// The corners of what a placed copy cuts, where it stands, in metres.
std::vector<Vec3> openingCorners(const Document& doc, const Object& use);

struct Cut {
  std::string element;         // a placed door or window
  std::vector<Vec3> opening;   // metres; empty: judged by the element's own bodies, as they stand in BIM
};
// Lets each of these cut the walls it stands in now. Changes only what differs. Returns what to tell the person.
std::vector<std::string> cutWalls(LapinEngine& lapin, const std::vector<Cut>& cuts);
// Makes the schedule above, once.
void listOpenings(LapinEngine& lapin);
// Brings every placed door and window into step: moved to another wall, or deleted. Run on leaving BIM.
void refreshOpenings(LapinEngine& lapin);
// refreshOpenings when the BIM screen is left (once).
void registerOpeningSteps();

}  // namespace ak::link
