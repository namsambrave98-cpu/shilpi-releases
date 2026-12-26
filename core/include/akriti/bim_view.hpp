// The BIM model (kept in the document, edited in the BIM screen) as it shows in 3D and 2D:
// locked solids, and a plan cut through each storey.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::bim {

// User text on every object that only shows the BIM model. Never edited, exported as IFC or sent back.
inline constexpr const char* kViewKey = "bim.view";

struct Storey {
  std::string name;
  double elevation = 0;  // mm
};

// Replaces what shows the BIM model: the solids of `stepPath` (empty: none) on layer "BIM", and for
// each storey a plan cut 1200 mm above its floor, drawn at the floor, on layer "BIM plan::<storey>"
// (only the lowest storey's is left on). Returns the number of solids shown. One undo step.
int showModel(Document& doc, const std::string& stepPath, const std::vector<Storey>& storeys);

// The plan half of showModel (bim_plans.cpp): cuts `all` through each storey, makes the layer
// "BIM plan::<storey>" and gives each line to `put`.
void showPlans(Document& doc, const TopoDS_Shape& all, const std::vector<Storey>& storeys,
               const std::function<void(const TopoDS_Shape&, LayerId)>& put);

}  // namespace ak::bim
