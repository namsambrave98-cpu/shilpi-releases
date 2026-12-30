// The BIM model (kept in the document, edited in the BIM screen) as it shows in 3D and 2D:
// its elements as solids that can be picked to read what they are, and a locked plan cut through
// each storey.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::bim {

// User text on every object that only shows the BIM model. Never exported as IFC or sent back.
inline constexpr const char* kViewKey = "bim.view";
inline constexpr const char* kShowStep = "From BIM";   // the undo step of what came from the BIM screen by itself
// What an element's solid says about it: its id in the model (the key SendToLapin's saved link uses
// too), its IFC class and the floor it stands on. Its name and colour are the object's own.
inline constexpr const char* kViewElementKey = "bim.element";
inline constexpr const char* kViewClassKey = "bim.class";
inline constexpr const char* kViewFloorKey = "bim.floor";

struct Storey {
  std::string name;
  double elevation = 0;  // mm
};

// Brings what shows the BIM model up to date with the solids of `stepPath` (empty: none) on layer
// "BIM": an element that is as it was keeps its objects, only what changed is replaced. For each
// storey a plan cut 1200 mm above its floor, drawn at the floor, goes on layer "BIM plan::<storey>"
// (only the lowest storey's is left on). The storeys are added to Design Studio's levels. An object that
// was sent to BIM and is on show is not shown a second time. Returns the number of solids that show
// the model. One undo step.
int showModel(Document& doc, const std::string& stepPath, const std::vector<Storey>& storeys);

// The floor each element stands on, from the engine's nodes (a JSON array): corrects the solids that
// are there and, with `next`, is used by the next showModel. Without it the floor is worked out from
// the height.
void setFloors(Document& doc, const std::string& nodes, bool next = false);

// The plan half of showModel (bim_plans.cpp): cuts `all` through each storey, makes the layer
// "BIM plan::<storey>" and gives each line to `put`.
void showPlans(Document& doc, const TopoDS_Shape& all, const std::vector<Storey>& storeys,
               const std::function<void(const TopoDS_Shape&, LayerId)>& put);

}  // namespace ak::bim
