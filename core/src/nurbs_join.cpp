// Edges between faces: counting, joining, letting go. See akriti/nurbs.hpp.
#include <akriti/work.hpp>
#include <akriti/mesh.hpp>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <ShapeFix_FixSmallFace.hxx>
#include <ShapeFix_Shell.hxx>
#include <ShapeFix_Wireframe.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <functional>
#include <numeric>

namespace ak::nurbs {

namespace {

// How often faces use each edge (a seam counts twice for its one face).
struct EdgeUse {
  TopoDS_Edge e;
  int uses = 0;
  bool seam = false;
};
std::vector<EdgeUse> edgeUses(const TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  TopTools_IndexedMapOfShape edges;
  std::vector<EdgeUse> r;
  for (int i = 1; i <= faces.Extent(); ++i)
    for (TopExp_Explorer e(faces(i), TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge x = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(x)) continue;
      const int k = edges.Add(x);
      if (k > int(r.size())) r.push_back({x, 0, BRep_Tool::IsClosed(x, TopoDS::Face(faces(i)))});
      ++r[std::size_t(k - 1)].uses;
    }
  return r;
}

int faceCount(const TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape f;
  TopExp::MapShapes(s, TopAbs_FACE, f);
  return f.Extent();
}

TopoDS_Shape together(const std::vector<TopoDS_Shape>& s) {
  if (s.size() == 1) return s[0];
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  for (auto& x : s) b.Add(c, x);
  return c;
}

}  // namespace

EdgeCounts countEdges(const TopoDS_Shape& s) {
  EdgeCounts n;
  if (const auto t = mesh::topologyOf(s)) {
    for (auto& e : t->edges) ++(e.uses.size() == 1 ? n.naked : e.uses.size() > 2 ? n.nonManifold : n.joined);
    return n;
  }
  for (auto& e : edgeUses(s)) {
    if (e.uses == 1) ++n.naked;
    else if (e.uses > 2) ++n.nonManifold;
    else if (e.seam) ++n.seams;
    else ++n.joined;
  }
  return n;
}

std::vector<TopoDS_Shape> edgesOf(const TopoDS_Shape& s, EdgeKind kind) {
  std::vector<TopoDS_Shape> r;
  if (const auto m = mesh::of(s)) {
    const auto t = mesh::topologyOf(s);
    for (std::size_t i = 0; i < t->edges.size() && r.size() < 100000; ++i)
      if (const auto u = t->edges[i].uses.size(); kind == EdgeKind::All || (kind == EdgeKind::Naked && u == 1) || (kind == EdgeKind::NonManifold && u > 2))
        r.push_back(mesh::edgeShape(*m, *t, int(i)));
    return r;
  }
  for (auto& e : edgeUses(s))
    if (kind == EdgeKind::All || (kind == EdgeKind::Naked && e.uses == 1) || (kind == EdgeKind::NonManifold && e.uses > 2)) r.push_back(e.e);
  return r;
}

TopoDS_Shape joinSurfaces(const std::vector<TopoDS_Shape>& parts, double tol, bool nonManifold, int* joinedEdges,
                          BRepTools_History* history) {
  if (parts.empty()) throw GeometryError("pick surfaces to join");
  int faces = 0, joins = 0;
  // Two edges further apart than twice the tolerance are not joined.
  BRepBuilderAPI_Sewing sew(2 * tol, true, true, true, nonManifold);
  for (auto& p : parts) {
    sew.Add(p);
    faces += faceCount(p);
    joins += countEdges(p).joined + countEdges(p).nonManifold;
  }
  sew.Perform(work::Progress().range());
  work::check();
  const TopoDS_Shape s = sew.SewedShape();
  if (s.IsNull() || faceCount(s) != faces) throw GeometryError("these surfaces could not be joined without losing one");
  if (history)
    for (auto& p : parts) {
      TopTools_IndexedMapOfShape f;
      TopExp::MapShapes(p, TopAbs_FACE, f);
      for (int i = 1; i <= f.Extent(); ++i)
        if (sew.IsModified(f(i))) history->AddModified(f(i), sew.Modified(f(i)));
    }
  if (joinedEdges) *joinedEdges = countEdges(s).joined + countEdges(s).nonManifold - joins;
  std::vector<TopoDS_Shape> out;
  TopTools_IndexedMapOfShape inShell;
  for (TopExp_Explorer e(s, TopAbs_SHELL); e.More(); e.Next()) {
    TopoDS_Shell sh = TopoDS::Shell(e.Current());
    TopExp::MapShapes(sh, TopAbs_FACE, inShell);
    const EdgeCounts n = countEdges(sh);
    if (n.naked == 0 && n.nonManifold == 0) {
      sh.Closed(true);
      TopoDS_Solid so;
      BRep_Builder b;
      b.MakeSolid(so);
      b.Add(so, sh);
      BRepLib::OrientClosedSolid(so);
      out.push_back(so);
    } else {
      out.push_back(sh);
    }
  }
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next())
    if (!inShell.Contains(e.Current())) out.push_back(e.Current());
  return together(out);
}

std::vector<TopoDS_Shape> unjoinEdges(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& edges) {
  TopTools_IndexedMapOfShape cut, faces;
  for (auto& e : edges)
    for (TopExp_Explorer x(e, TopAbs_EDGE); x.More(); x.Next()) cut.Add(x.Current());
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  bool any = false;
  for (auto& u : edgeUses(s))
    if (cut.Contains(u.e) && u.uses > 1 && !u.seam) any = true;
  if (!any) throw GeometryError("pick edges where two surfaces are joined (a closed surface's own seam cannot come apart)");
  // Each face gets its own copy of the edges that are cut; it keeps the others.
  BRep_Builder b;
  std::vector<TopoDS_Face> out;
  std::vector<TopTools_IndexedMapOfShape> kept(std::size_t(faces.Extent()));
  for (int i = 1; i <= faces.Extent(); ++i) {
    const TopoDS_Face placed = TopoDS::Face(faces(i)), f = TopoDS::Face(placed.Oriented(TopAbs_FORWARD));
    TopLoc_Location loc;
    Handle(Geom_Surface) g = BRep_Tool::Surface(f, loc);
    TopoDS_Face n;
    b.MakeFace(n, g, loc, BRep_Tool::Tolerance(f));
    TopTools_IndexedMapOfShape from;  // cut edges of this face and their copies, side by side
    std::vector<TopoDS_Edge> copy;
    for (TopoDS_Iterator w(f); w.More(); w.Next()) {
      if (w.Value().ShapeType() != TopAbs_WIRE) continue;
      TopoDS_Wire nw;
      b.MakeWire(nw);
      for (TopoDS_Iterator e(w.Value().Oriented(TopAbs_FORWARD)); e.More(); e.Next()) {
        const TopoDS_Edge x = TopoDS::Edge(e.Value());
        if (!cut.Contains(x) || BRep_Tool::IsClosed(x, f)) {
          b.Add(nw, x);
          kept[std::size_t(i - 1)].Add(x);
          continue;
        }
        const int k = from.Add(x);
        if (k > int(copy.size())) {
          double p, q, p2, q2;
          TopoDS_Edge c;
          b.MakeEdge(c, BRep_Tool::Curve(x, p, q), BRep_Tool::Tolerance(x));
          b.UpdateEdge(c, BRep_Tool::CurveOnSurface(TopoDS::Edge(x.Oriented(TopAbs_FORWARD)), f, p2, q2), n, BRep_Tool::Tolerance(x));
          b.Range(c, p, q);
          b.SameParameter(c, BRep_Tool::SameParameter(x)), b.SameRange(c, BRep_Tool::SameRange(x));
          TopoDS_Vertex v0, v1;
          TopExp::Vertices(TopoDS::Edge(x.Oriented(TopAbs_FORWARD)), v0, v1);
          b.Add(c, v0.Oriented(TopAbs_FORWARD));
          b.Add(c, v1.Oriented(TopAbs_REVERSED));
          copy.push_back(c);
        }
        b.Add(nw, copy[std::size_t(k - 1)].Oriented(x.Orientation()));
      }
      nw.Closed(w.Value().Closed());
      b.Add(n, nw.Oriented(w.Value().Orientation()));
    }
    n.Orientation(placed.Orientation());
    out.push_back(n);
  }
  // The faces that still share an edge stay together.
  std::vector<int> group(out.size());
  std::iota(group.begin(), group.end(), 0);
  std::function<int(int)> root = [&](int i) { return group[std::size_t(i)] == i ? i : group[std::size_t(i)] = root(group[std::size_t(i)]); };
  TopTools_IndexedMapOfShape seen;
  std::vector<int> owner;
  for (std::size_t i = 0; i < out.size(); ++i)
    for (int k = 1; k <= kept[i].Extent(); ++k) {
      if (BRep_Tool::Degenerated(TopoDS::Edge(kept[i](k)))) continue;
      const int e = seen.Add(kept[i](k));
      if (e > int(owner.size())) owner.push_back(int(i));
      else group[std::size_t(root(int(i)))] = root(owner[std::size_t(e - 1)]);
    }
  std::vector<TopoDS_Shape> parts;
  for (std::size_t r = 0; r < out.size(); ++r) {
    if (root(int(r)) != int(r)) continue;
    std::vector<TopoDS_Shape> mine;
    for (std::size_t i = 0; i < out.size(); ++i)
      if (root(int(i)) == int(r)) mine.push_back(out[i]);
    if (mine.size() == 1) {
      parts.push_back(mine[0]);
      continue;
    }
    TopoDS_Shell sh;
    b.MakeShell(sh);
    for (auto& f : mine) b.Add(sh, f);
    parts.push_back(sh);
  }
  return parts;
}

TopoDS_Shape removeMicro(const TopoDS_Shape& s, double largest, int& faces, int& edges) {
  auto count = [](const TopoDS_Shape& x, TopAbs_ShapeEnum t) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(x, t, m);
    return m.Extent();
  };
  const int f0 = count(s, TopAbs_FACE), e0 = count(s, TopAbs_EDGE), open0 = countEdges(s).naked;
  const double area = geom::area(s);
  double size = largest;
  auto small = [&](const TopoDS_Shape& x) {  // faces narrower than the size, closed up behind them
    ShapeFix_FixSmallFace f;
    f.Init(x);
    f.SetPrecision(size), f.SetMaxTolerance(2 * size);
    f.Perform();
    return f.FixShape();
  };
  auto shortOnes = [&](const TopoDS_Shape& x) {  // edges shorter than the size, joined to the next
    Handle(ShapeFix_Wireframe) w = new ShapeFix_Wireframe(x);
    w->SetPrecision(size), w->SetMaxTolerance(2 * size);
    w->ModeDropSmallEdges() = true;
    w->FixSmallEdges();
    return w->Shape();
  };
  // A result counts when it is sound, no more open than before, and as large as it was but for
  // strips of that size along its edges.
  auto sound = [&](const TopoDS_Shape& x) {
    if (x.IsNull() || !BRepCheck_Analyzer(x).IsValid() || countEdges(x).naked > open0) return false;
    double strip = 0;
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) strip += geom::length(e.Current()) * size;
    return count(x, TopAbs_SOLID) == count(s, TopAbs_SOLID) && std::abs(geom::area(x) - area) <= strip;
  };
  TopoDS_Shape best = s;
  faces = edges = 0;
  bool good = BRepCheck_Analyzer(s).IsValid();
  // What is not sound is mended with as little change as will do; else everything that small goes.
  const bool mend = !good;
  for (int k = 0; k < (mend ? 9 : 3) && !(mend && good); ++k) {
    const int way = 2 - k % 3;
    size = mend ? largest * (k < 3 ? 0.2 : k < 6 ? 0.5 : 1) : largest;
    TopoDS_Shape x;
    try {
      x = way == 0 ? shortOnes(small(s)) : way == 1 ? small(s) : shortOnes(s);
    } catch (const Standard_Failure&) {
      continue;
    }
    if (!sound(x)) continue;
    const int f = f0 - count(x, TopAbs_FACE), e = e0 - count(x, TopAbs_EDGE);
    if ((!good || f + e > 0) && (f + e > faces + edges || !good)) best = x, faces = f, edges = e, good = true;
  }
  if (!good) throw GeometryError("small edges and faces are not what is wrong here, or closing up behind them would change the object");
  return best;
}

}  // namespace ak::nurbs
