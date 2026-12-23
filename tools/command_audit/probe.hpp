// Shared checks for the command audit: is a result sound, and does it measure what it should.
#pragma once
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/tessellate.hpp>

#include <BRepCheck_Analyzer.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <Standard_Failure.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace audit {
using namespace ak;

inline std::string ref(ObjectId id) { return "#" + std::to_string(id); }

inline int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, t, m);
  return m.Extent();
}
// Edges used by one face only (holes in a skin).
inline int naked(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndUniqueAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
  int n = 0;
  for (int i = 1; i <= m.Extent(); ++i) {
    TopoDS_Edge e = TopoDS::Edge(m.FindKey(i));
    if (BRep_Tool::Degenerated(e) || m(i).Extent() != 1) continue;
    if (BRep_Tool::IsClosed(e, TopoDS::Face(m(i).First()))) continue;
    ++n;
  }
  return n;
}
// How far the picture's triangles and edge lines stray outside the exact box.
inline double stray(const TopoDS_Shape& s) {
  DisplayMesh m = tessellate(s);
  BBox b = geom::boundingBox(s, true);
  double out = 0;
  auto see = [&](const std::vector<float>& p) {
    for (std::size_t i = 0; i + 2 < p.size(); i += 3) {
      const double q[3] = {p[i] + m.origin.x, p[i + 1] + m.origin.y, p[i + 2] + m.origin.z};
      const double lo[3] = {b.min.x, b.min.y, b.min.z}, hi[3] = {b.max.x, b.max.y, b.max.z};
      for (int k = 0; k < 3; ++k) out = std::max({out, lo[k] - q[k], q[k] - hi[k]});
    }
  };
  see(m.positions);
  see(m.edgePoints);
  return out;
}
inline double displayArea(const TopoDS_Shape& s) {
  DisplayMesh m = tessellate(s);
  double a = 0;
  auto at = [&](std::uint32_t i) { return Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]}; };
  for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    Vec3 p = at(m.indices[t]), q = at(m.indices[t + 1]), r = at(m.indices[t + 2]);
    a += (q - p).cross(r - p).length() / 2;
  }
  return a;
}
}  // namespace audit
