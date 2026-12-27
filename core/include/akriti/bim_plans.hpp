// Lapin's own plan of each storey as the locked background of the 2D screen. The lines come as the
// DXF Lapin writes of its plan view (profile "round-trip"), where each entity names its element.
#pragma once

#include <akriti/bim_view.hpp>

#include <TopoDS_Shape.hxx>

#include <string>
#include <vector>

namespace ak::bim {

struct PlanCurve {
  TopoDS_Shape shape;     // at height 0, in model units
  std::string element;    // the BIM element it is drawn for (its GlobalId), empty for none
  std::string name;       // and its name
};

// The lines, arcs, circles, ellipses and polylines of a DXF in millimetres, blocks opened out.
// Texts, fills, hatches and dimensions are left out. `mmPerModelUnit`: see units::mm.
std::vector<PlanCurve> readPlanDxf(const std::string& dxf, double mmPerModelUnit);

// Lapin's plan of a storey, for the next showPlans of that storey to draw instead of its own cut.
// Taken once.
void offerPlan(const std::string& storey, std::string dxf);
void forgetOfferedPlans();
bool hasOfferedPlans();

// Puts one storey's plan on its locked layer "BIM plan::<storey>", in place of what was there.
// false: it shows this already (nothing changed) or the DXF has no lines. One undo step.
bool placePlan(Document& doc, const Storey& storey, const std::string& dxf);

}  // namespace ak::bim
