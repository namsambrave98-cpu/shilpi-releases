// Gives a stretched or sheared shape its planes, lines and ellipses back.
#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <functional>

namespace ak::analytic {

using PointMap = std::function<gp_Pnt(const gp_Pnt&)>;

// `made` is `from` under the affine `map`, as the kernel wrote it. Without a map, only flat faces
// and straight edges are recognised.
TopoDS_Shape restore(const TopoDS_Shape& made, const TopoDS_Shape& from, const PointMap& map = {});

}  // namespace ak::analytic
