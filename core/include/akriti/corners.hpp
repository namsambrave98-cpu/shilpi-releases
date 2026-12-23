// Moving corners and edges of solids and joined surfaces: the faces around follow.
#pragma once

#include <akriti/document.hpp>

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <vector>

namespace ak::corners {

// The corners of a solid or a joined surface, numbered from 0.
std::vector<Vec3> of(const TopoDS_Shape& s);
inline bool holds(const Object& o) { return o.kind() == GeomKind::PolySurface || o.kind() == GeomKind::Solid; }
int nearest(const TopoDS_Shape& s, const Vec3& p);
// Straight edges stay straight and flat faces stay flat where they can; a face with four sides
// may twist. Throws GeometryError when a face cannot follow.
TopoDS_Shape move(const TopoDS_Shape& s, const std::vector<int>& which, const Vec3& delta);
TopoDS_Shape move(const TopoDS_Shape& s, const std::vector<int>& which, const gp_Trsf& by);  // the corners turn or move by it

}  // namespace ak::corners
