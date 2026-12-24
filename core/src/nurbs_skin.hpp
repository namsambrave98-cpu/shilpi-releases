// Lining up curves that a surface is stretched over (internal to akriti_core).
#pragma once

#include "nurbs_core.hpp"

#include <vector>

namespace ak::nurbs {

bool isClosedCurve(const Handle(Geom_BSplineCurve)& c);
// Each curve runs the way the one before it does; closed ones start at the place that faces the
// start of the one before. Throws when open and closed curves are mixed.
void lineUp(std::vector<Handle(Geom_BSplineCurve)>& curves);
// The same degree and knots for all, over [0, 1]; no curve changes its shape.
std::vector<Spline> compatible(const std::vector<Handle(Geom_BSplineCurve)>& curves);

}  // namespace ak::nurbs
