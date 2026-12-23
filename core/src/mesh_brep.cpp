// A mesh as surfaces: one flat face for each mesh face (or for each flat patch), sharing edges.
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>

#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Builder.hxx>
#include <BRepLib.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <vector>

namespace ak::mesh {

TopoDS_Shape toBrep(const Mesh& src, bool mergeFlat) {
  if (src.f.size() > 50000) throw GeometryError("this mesh has " + std::to_string(src.f.size()) + " faces; reduce it below 50000 first (ReduceMesh)");
  const double tol = std::max(1e-4, box(src).diagonal() * 1e-7);
  const Mesh m = triangulated(withoutDegenerate(unified(src), 1e-7), tol / 2);
  const Topology t(m);
  std::vector<TopoDS_Vertex> v;
  for (int i : t.first) v.push_back(BRepBuilderAPI_MakeVertex(occ::P(m.v[i])).Vertex());
  std::vector<TopoDS_Edge> e;
  for (auto& x : t.edges) e.push_back(BRepBuilderAPI_MakeEdge(v[x.a], v[x.b]).Edge());
  BRep_Builder b;
  TopoDS_Shell shell;
  b.MakeShell(shell);
  int n = 0;
  for (std::size_t f = 0; f < m.f.size(); ++f) {
    const Vec3 nn = faceNormal(m, int(f));
    if (nn.length() < 0.5) continue;
    BRepBuilderAPI_MakeWire w;
    for (int s = 0; s < m.f[f].size(); ++s) {
      const int k = t.sides[f][s];
      if (k < 0) continue;
      const bool along = t.at[m.f[f][s]] == t.edges[k].a;
      w.Add(TopoDS::Edge(along ? e[k] : e[k].Reversed()));
    }
    if (!w.IsDone()) continue;
    BRepBuilderAPI_MakeFace mk(gp_Pln(occ::P(faceCentre(m, int(f))), occ::D(nn)), w.Wire(), true);
    if (!mk.IsDone()) continue;
    b.Add(shell, mk.Face());
    ++n;
  }
  if (n == 0) throw GeometryError("the mesh has no face with an area");
  TopoDS_Shape out = shell;
  if (n == 1) out = TopExp_Explorer(shell, TopAbs_FACE).Current();
  else if (closed(m) && manifold(m)) {
    TopoDS_Solid solid;
    b.MakeSolid(solid);
    shell.Closed(true);
    b.Add(solid, shell);
    out = solid;
  }
  BRepLib::UpdateTolerances(out);
  if (mergeFlat && n > 1) {
    ShapeUpgrade_UnifySameDomain u(out, true, true, false);
    u.SetLinearTolerance(tol);
    u.SetAngularTolerance(1e-5);
    try {
      u.Build();
      if (!u.Shape().IsNull()) out = u.Shape();
    } catch (const Standard_Failure&) {
    }
  }
  return out;
}

}  // namespace ak::mesh
