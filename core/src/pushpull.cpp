// The Push Pull mode's modelling (akriti/pushpull.hpp).
//
// Drawing works plane by plane. In each plane the new edges, the loose lines they touch and
// the borders of the faces already there are laid over one very large face; the general fuse
// cuts that face into every region the lines enclose. A region on an existing face is a piece
// of that face (the face's own object is split the same way, so that solids stay closed); a
// region off every face that the new edges border is a new surface. What then bounds no face
// stays as lines.
#include <akriti/pushpull.hpp>

#include <akriti/geometry.hpp>

#include "command_helpers.hpp"

#include <BOPAlgo_Builder.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepBuilderAPI_TransitionMode.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepClass3d_SolidExplorer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ak::pp {

using namespace cmdutil;

namespace {

// How near counts as touching. Snapped points are exact; this covers typed lengths and imports.
double tolOf(const Document& d) { return std::max(d.state().absoluteTolerance, 1e-4) * 10; }

std::vector<TopoDS_Face> facesOf(const TopoDS_Shape& s) {
  std::vector<TopoDS_Face> out;
  TopTools_IndexedMapOfShape seen;
  TopExp::MapShapes(s, TopAbs_FACE, seen);
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next())
    if (seen.Contains(x.Current())) out.push_back(TopoDS::Face(x.Current()));
  return out;
}
std::vector<TopoDS_Edge> edgesOf(const TopoDS_Shape& s) {
  TopTools_IndexedMapOfShape seen;
  TopExp::MapShapes(s, TopAbs_EDGE, seen);
  std::vector<TopoDS_Edge> out;
  for (int i = 1; i <= seen.Extent(); ++i)
    if (!BRep_Tool::Degenerated(TopoDS::Edge(seen(i)))) out.push_back(TopoDS::Edge(seen(i)));
  return out;
}
Vec3 along(const TopoDS_Edge& e, double t) {
  BRepAdaptor_Curve c(e);
  return occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * t));
}
double lengthOf(const TopoDS_Edge& e) {
  GProp_GProps p;
  BRepGProp::LinearProperties(e, p);
  return p.Mass();
}
Bnd_Box boxOf(const TopoDS_Shape& s) {
  Bnd_Box b;
  BRepBndLib::Add(s, b);
  return b;
}
template <class Range>
TopoDS_Compound compoundOf(const Range& shapes) {
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  for (const auto& s : shapes) b.Add(c, s);
  return c;
}
double apart(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRepExtrema_DistShapeShape d(a, b);
  return d.IsDone() ? d.Value() : 1e100;
}
double apart(const Vec3& p, const TopoDS_Shape& s) { return apart(geom::point(p).shape, s); }
bool onEdges(const Vec3& p, const std::vector<TopoDS_Edge>& edges, double tol) {
  const gp_Pnt q = occ::P(p);
  for (const auto& e : edges) {
    Bnd_Box b = boxOf(e);
    b.Enlarge(tol);
    if (!b.IsOut(q) && apart(p, e) < tol) return true;
  }
  return false;
}

bool inPlane(const TopoDS_Edge& e, const Plane& pl, double tol) {
  const Vec3 n = pl.normal();
  for (double t : {0.0, 0.21, 0.5, 0.79, 1.0})
    if (std::abs((along(e, t) - pl.origin).dot(n)) > tol) return false;
  return true;
}
bool faceInPlane(const TopoDS_Face& f, const Plane& pl, double tol) {
  BRepAdaptor_Surface a(f);
  if (a.GetType() != GeomAbs_Plane) return false;
  const gp_Pln p = a.Plane();
  const Vec3 n = occ::toVec(p.Axis().Direction());
  return std::abs(n.dot(pl.normal())) > 1 - 1e-7 && std::abs((occ::toVec(p.Location()) - pl.origin).dot(pl.normal())) < tol;
}
Plane planeThrough(const Vec3& origin, const Vec3& normal) {
  const Vec3 n = normal.normalized();
  Vec3 x = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1}.cross(n) : Vec3{0, 1, 0}.cross(n);
  x = x.normalized();
  return {origin, x, n.cross(x).normalized()};
}
// The side of a plane that faces up (or towards the reader of a front or side view).
Vec3 upward(Vec3 n) {
  const double a = std::abs(n.z) > 1e-6 ? n.z : std::abs(n.y) > 1e-6 ? -n.y : n.x;
  return a < 0 ? n * -1.0 : n;
}
std::optional<Plane> fitPlane(const std::vector<TopoDS_Edge>& edges, double tol) {
  std::vector<Vec3> p;
  for (const auto& e : edges)
    for (double t : {0.0, 0.25, 0.5, 0.75, 1.0}) p.push_back(along(e, t));
  if (p.size() < 3) return std::nullopt;
  // The two points farthest apart, then the one farthest from the line through them.
  const Vec3 a = p[0];
  Vec3 b = a, c = a;
  for (const auto& q : p)
    if ((q - a).length() > (b - a).length()) b = q;
  if ((b - a).length() < tol) return std::nullopt;
  const Vec3 d = (b - a).normalized();
  auto off = [&](const Vec3& q) { return (q - a - d * (q - a).dot(d)).length(); };
  for (const auto& q : p)
    if (off(q) > off(c)) c = q;
  if (off(c) < tol) return std::nullopt;
  const Plane pl = planeThrough(a, upward((b - a).cross(c - a).normalized()));
  for (const auto& q : p)
    if (std::abs((q - pl.origin).dot(pl.normal())) > tol) return std::nullopt;
  return pl;
}
bool samePlane(const Plane& a, const Plane& b, double tol) {
  return std::abs(a.normal().dot(b.normal())) > 1 - 1e-7 && std::abs((b.origin - a.origin).dot(a.normal())) < tol;
}

// A point inside the face's border, and the normal pointing out of what it bounds. (The faces
// asked about are flat, or their normal near the middle will do.)
bool outward(const TopoDS_Face& f, Vec3& at, Vec3& normal) {
  gp_Pnt p;
  if (!BRepClass3d_SolidExplorer::FindAPointInTheFace(f, p)) return false;
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  gp_Vec n;
  gp_Pnt q;
  BRepGProp_Face(f).Normal((u0 + u1) / 2, (v0 + v1) / 2, q, n);
  if (n.Magnitude() < 1e-12) return false;
  at = occ::toVec(p), normal = occ::toVec(n).normalized();
  return true;
}

// Objects whose faces and lines the mode works on: plain geometry in the model that may be picked.
bool plain(const Document& d, const Object& o) {
  if (o.block || o.annotation || o.light || o.detail || o.clip || o.subd || o.cage || o.space != 0) return false;
  if (o.drafting && o.drafting->fill) return false;
  const GeomKind k = o.kind();
  return (k == GeomKind::Curve || k == GeomKind::Surface || k == GeomKind::PolySurface || k == GeomKind::Solid) && d.isSelectable(o);
}

Object freshObject(const Document& d) {
  Object o;
  o.layer = d.state().currentLayer;
  return o;
}
ObjectId addAs(Document& d, const Object& like, const TopoDS_Shape& s, const char* tag) {
  Object o = like;
  o.id = kNoObject, o.shape = s, o.names = nameFresh(s, nextTag(tag)), o.history.reset(), o.mapping.reset(), o.faceMaterials.clear(), o.decals.reset(), o.measured.reset();
  return d.add(std::move(o));
}
void put(Document& d, ObjectId id, const TopoDS_Shape& s, const char* tag) {
  Object o = *d.get(id);
  o.shape = s, o.names = nameFresh(s, nextTag(tag)), o.history.reset(), o.measured.reset();
  d.replace(id, o);
}

// One undo step around a change; inside another step it just joins it.
struct Step {
  Document& d;
  bool mine, done = false;
  Step(Document& doc, const char* label) : d(doc), mine(true) { d.begin(label); }
  void commit() { d.commit(), done = true; }
  ~Step() {
    if (!done) d.rollback();
  }
};

// Internal edges (lines that end inside a face and cut nothing) come off the faces.
TopoDS_Shape withoutInternal(const TopoDS_Face& f) {
  std::vector<TopoDS_Shape> loose;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next())
    for (TopoDS_Iterator e(w.Current()); e.More(); e.Next())
      if (e.Value().Orientation() == TopAbs_INTERNAL || e.Value().Orientation() == TopAbs_EXTERNAL || w.Current().Orientation() == TopAbs_INTERNAL)
        loose.push_back(e.Value());
  bool vertices = false;
  for (TopoDS_Iterator i(f); i.More(); i.Next()) vertices = vertices || i.Value().ShapeType() == TopAbs_VERTEX;
  if (loose.empty() && !vertices) return f;
  BRep_Builder b;
  TopoDS_Face out = TopoDS::Face(f.EmptyCopied());
  out.Orientation(TopAbs_FORWARD);
  for (TopoDS_Iterator w(f.Oriented(TopAbs_FORWARD)); w.More(); w.Next()) {
    if (w.Value().ShapeType() != TopAbs_WIRE || w.Value().Orientation() == TopAbs_INTERNAL) continue;
    TopoDS_Wire wire;
    b.MakeWire(wire);
    int kept = 0;
    for (TopoDS_Iterator e(w.Value()); e.More(); e.Next())
      if (e.Value().Orientation() == TopAbs_FORWARD || e.Value().Orientation() == TopAbs_REVERSED) b.Add(wire, e.Value()), ++kept;
    if (!kept) continue;
    wire.Closed(BRep_Tool::IsClosed(wire));
    b.Add(out, wire.Oriented(w.Value().Orientation()));
  }
  out.Orientation(f.Orientation());
  return out;
}

// The pieces the edges cut each other into.
std::vector<TopoDS_Edge> pieces(const std::vector<TopoDS_Edge>& edges) {
  if (edges.size() < 2) return edges;
  BOPAlgo_Builder gf;
  for (const auto& e : edges) gf.AddArgument(e);
  gf.Perform();
  if (gf.HasErrors()) return edges;
  return edgesOf(gf.Shape());
}

// Every region the edges enclose in the plane.
std::vector<TopoDS_Face> regions(const std::vector<TopoDS_Edge>& edges, const Plane& pl) {
  Bnd_Box box;
  for (const auto& e : edges) BRepBndLib::Add(e, box);
  if (box.IsVoid()) return {};
  const Vec3 lo = occ::toVec(box.CornerMin()), hi = occ::toVec(box.CornerMax());
  const double reach = (hi - lo).length() * 2 + 1000;
  Vec3 mid = (lo + hi) * 0.5;
  mid = mid - pl.normal() * (mid - pl.origin).dot(pl.normal());
  const gp_Pln plane(gp_Ax3(occ::P(mid), occ::D(pl.normal()), occ::D(pl.xAxis)));
  const TopoDS_Face sheet = BRepBuilderAPI_MakeFace(plane, -reach, reach, -reach, reach).Face();
  BOPAlgo_Builder gf;
  gf.AddArgument(sheet);
  for (const auto& e : edges) gf.AddArgument(e);
  gf.Perform();
  if (gf.HasErrors()) return {};
  std::vector<TopoDS_Face> out;
  // Every face of the result is a piece of the sheet.
  for (const auto& s : facesOf(gf.Shape())) {
    TopoDS_Face f = TopoDS::Face(withoutInternal(s));
    Vec3 at, n;
    if (!outward(f, at, n)) continue;
    Bnd_Box b = boxOf(f);
    const Vec3 size = occ::toVec(b.CornerMax()) - occ::toVec(b.CornerMin());
    if (size.length() > reach * 1.5) continue;  // the sheet around everything
    if (n.dot(pl.normal()) < 0) f.Reverse();
    out.push_back(f);
  }
  return out;
}

// The object's faces cut along the edges, neighbours sharing the new edges. Nothing when no face is cut.
std::optional<TopoDS_Shape> splitShape(const TopoDS_Shape& shape, const std::vector<TopoDS_Edge>& cutters) {
  const auto faces = facesOf(shape);
  BOPAlgo_Builder gf;
  gf.AddArgument(shape);
  for (const auto& e : cutters) gf.AddArgument(e);
  gf.Perform();
  if (gf.HasErrors()) throw GeometryError("the face could not be split there");
  BRep_Builder b;
  TopoDS_Shell shell;
  b.MakeShell(shell);
  bool cut = false;
  for (const auto& f : faces) {
    TopTools_ListOfShape parts = gf.Modified(f);
    if (parts.IsEmpty()) {
      b.Add(shell, f);
      continue;
    }
    cut = cut || parts.Extent() > 1;
    Vec3 at, n;
    outward(f, at, n);
    for (const auto& s : parts) {
      TopoDS_Face g = TopoDS::Face(withoutInternal(TopoDS::Face(s)));
      Vec3 gat, gn;
      // Each piece faces the way the whole did.
      BRepAdaptor_Surface su(f);
      if (su.GetType() == GeomAbs_Plane && outward(g, gat, gn) && gn.dot(n) < 0) g.Reverse();
      b.Add(shell, g);
    }
  }
  if (!cut) return std::nullopt;
  return shell;
}
// A shell back to what the object was: a closed one a solid.
TopoDS_Shape solidIfClosed(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape near;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, near);
  for (int i = 1; i <= near.Extent(); ++i)
    if (!BRep_Tool::Degenerated(TopoDS::Edge(near.FindKey(i))) && near(i).Extent() < 2) return s;
  TopExp_Explorer x(s, TopAbs_SHELL);
  if (!x.More()) return s;
  TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(x.Current())).Solid();
  if (!BRepLib::OrientClosedSolid(solid)) return s;
  return solid;
}

// Faces sewn where they share borders: each connected set comes back on its own.
std::vector<TopoDS_Shape> sewn(const std::vector<TopoDS_Face>& faces, double tol) {
  if (faces.size() == 1) return {faces[0]};
  BRepBuilderAPI_Sewing sew(tol);
  for (const auto& f : faces) sew.Add(f);
  sew.Perform();
  const TopoDS_Shape r = sew.SewedShape();
  std::vector<TopoDS_Shape> out;
  if (r.ShapeType() == TopAbs_COMPOUND)
    for (TopoDS_Iterator i(r); i.More(); i.Next()) out.push_back(i.Value());
  else
    out.push_back(r);
  for (auto& s : out)
    if (s.ShapeType() == TopAbs_SHELL) s = solidIfClosed(s);
  return out;
}

// Whether two faces share a stretch of border.
bool shareBorder(const TopoDS_Face& a, const std::vector<TopoDS_Edge>& b, double tol) {
  for (const auto& e : edgesOf(a)) {
    const Vec3 mid = along(e, 0.5), third = along(e, 0.31);
    if (onEdges(mid, b, tol) && onEdges(third, b, tol)) return true;
  }
  return false;
}

struct Work {
  Document& doc;
  double tol;
  std::vector<TopoDS_Edge> added;    // the edges being drawn
  Bnd_Box reach;                     // around them
  std::vector<TopoDS_Face> made;     // new surfaces, not yet objects
  std::set<ObjectId> touched;
  int faces = 0;

  bool near(const TopoDS_Shape& s) const { return !boxOf(s).IsOut(reach); }

  // Loose lines in the model that the new edges touch, and those touching them in turn.
  std::vector<std::pair<ObjectId, std::vector<TopoDS_Edge>>> looseLines() const {
    std::vector<std::pair<ObjectId, std::vector<TopoDS_Edge>>> found, rest;
    for (ObjectId id : doc.objectIds()) {
      const auto o = doc.get(id);
      if (o->kind() == GeomKind::Curve && plain(doc, *o)) rest.push_back({id, edgesOf(o->shape)});
    }
    std::vector<TopoDS_Edge> front = added;
    while (!front.empty() && !rest.empty()) {
      Bnd_Box box;
      for (const auto& e : front) BRepBndLib::Add(e, box);
      box.Enlarge(tol);
      const TopoDS_Compound all = compoundOf(front);
      std::vector<TopoDS_Edge> next;
      for (std::size_t i = 0; i < rest.size();) {
        const TopoDS_Compound mine = compoundOf(rest[i].second);
        if (!boxOf(mine).IsOut(box) && apart(mine, all) < tol) {
          next.insert(next.end(), rest[i].second.begin(), rest[i].second.end());
          found.push_back(std::move(rest[i]));
          rest.erase(rest.begin() + long(i));
        } else {
          ++i;
        }
      }
      front = std::move(next);
    }
    return found;
  }

  std::vector<Plane> planes(const std::optional<Plane>& hint) const {
    std::vector<Plane> out;
    auto add = [&](const Plane& p) {
      for (const auto& q : out)
        if (samePlane(p, q, tol)) return;
      // Only planes that hold at least one of the new edges.
      for (const auto& e : added)
        if (inPlane(e, p, tol)) return void(out.push_back(p));
    };
    if (hint) add(*hint);
    if (const auto p = fitPlane(added, tol)) add(*p);
    std::vector<TopoDS_Edge> neighbours;
    for (const auto& [id, edges] : looseLines()) neighbours.insert(neighbours.end(), edges.begin(), edges.end());
    std::vector<TopoDS_Edge> chain = added;
    chain.insert(chain.end(), neighbours.begin(), neighbours.end());
    if (const auto p = fitPlane(chain, tol)) add(*p);
    for (ObjectId id : doc.objectIds()) {
      const auto o = doc.get(id);
      if (!plain(doc, *o) || !hasFaces(*o) || !near(o->shape)) continue;
      for (const auto& f : facesOf(o->shape)) {
        if (!near(f)) continue;
        BRepAdaptor_Surface a(f);
        if (a.GetType() == GeomAbs_Plane) {
          const Plane p = planeThrough(occ::toVec(a.Plane().Location()), upward(occ::toVec(a.Plane().Axis().Direction())));
          for (const auto& e : added)
            if (inPlane(e, p, tol) && apart(along(e, 0.5), f) < tol) {
              add(p);
              break;
            }
        }
        for (const auto& e : edgesOf(f)) neighbours.push_back(e);
      }
    }
    // A plane spanned by a new edge and a line or border that meets one of its ends.
    for (const auto& e : added) {
      const Vec3 a = along(e, 0), b = along(e, 1);
      for (const auto& g : neighbours) {
        const Vec3 c = along(g, 0), d = along(g, 1);
        if (std::min({(a - c).length(), (a - d).length(), (b - c).length(), (b - d).length()}) > tol) continue;
        if (const auto p = fitPlane({e, g}, tol)) add(*p);
        if (out.size() > 24) return out;
      }
    }
    return out;
  }

  void inOnePlane(const Plane& pl) {
    std::vector<TopoDS_Edge> fresh, cutters;
    for (const auto& e : added)
      if (inPlane(e, pl, tol)) fresh.push_back(e);
    if (fresh.empty()) return;
    cutters = fresh;
    for (const auto& [id, edges] : looseLines())
      for (const auto& e : edges)
        if (inPlane(e, pl, tol)) cutters.push_back(e);

    // Faces already there: split them.
    std::vector<TopoDS_Face> there;
    for (ObjectId id : doc.objectIds()) {
      auto o = doc.get(id);
      if (!plain(doc, *o) || !hasFaces(*o) || !near(o->shape)) continue;
      std::vector<TopoDS_Face> flat;
      for (const auto& f : facesOf(o->shape))
        if (near(f) && faceInPlane(f, pl, tol)) flat.push_back(f);
      if (flat.empty()) continue;
      if (const auto split = splitShape(o->shape, cutters)) {
        const int before = int(facesOf(o->shape).size());
        const bool solid = o->kind() == GeomKind::Solid;
        TopoDS_Shape s = *split;
        if (solid) s = solidIfClosed(s);
        else if (facesOf(s).size() == 1) s = facesOf(s)[0];
        faces += int(facesOf(s).size()) - before;
        put(doc, id, s, "draw");
        touched.insert(id);
        o = doc.get(id);
      }
      for (const auto& f : facesOf(o->shape))
        if (near(f) && faceInPlane(f, pl, tol)) there.push_back(f);
    }

    // What the lines enclose where there is no face yet. Borders of faces standing in
    // other planes close an outline as well as lines do.
    std::vector<TopoDS_Edge> all = cutters;
    std::vector<TopoDS_Shape> standing = {made.begin(), made.end()};
    for (ObjectId id : doc.objectIds()) {
      const auto o = doc.get(id);
      if (plain(doc, *o) && hasFaces(*o) && near(o->shape)) standing.push_back(o->shape);
    }
    for (const auto& s : standing)
      for (const auto& f : facesOf(s))
        if (!faceInPlane(f, pl, tol))
          for (const auto& e : edgesOf(f))
            if (inPlane(e, pl, tol)) all.push_back(e);
    for (const auto& f : there)
      for (const auto& e : edgesOf(f)) all.push_back(e);
    for (const auto& f : made)
      if (faceInPlane(f, pl, tol)) {
        there.push_back(f);
        for (const auto& e : edgesOf(f)) all.push_back(e);
      }
    for (const auto& r : regions(all, pl)) {
      Vec3 at, n;
      if (!outward(r, at, n)) continue;
      bool covered = false;
      for (const auto& f : there)
        if (!boxOf(f).IsOut(occ::P(at)) && apart(at, f) < tol) covered = true;
      if (covered) continue;
      bool bordersNew = false;
      for (const auto& e : edgesOf(r))
        if (onEdges(along(e, 0.5), fresh, tol) && onEdges(along(e, 0.27), fresh, tol)) bordersNew = true;
      if (!bordersNew) continue;
      made.push_back(r);
      ++faces;
    }
  }

  // New surfaces join the open surfaces they share a border with.
  std::vector<ObjectId> keepFaces() {
    std::vector<ObjectId> out;
    if (made.empty()) return out;
    std::vector<TopoDS_Edge> borders;
    for (const auto& f : made)
      for (const auto& e : edgesOf(f)) borders.push_back(e);
    std::vector<TopoDS_Face> all = made;
    std::vector<ObjectId> joined;
    for (ObjectId id : doc.objectIds()) {
      const auto o = doc.get(id);
      if (!plain(doc, *o) || !hasFaces(*o) || o->kind() == GeomKind::Solid || !near(o->shape)) continue;
      bool share = false;
      for (const auto& f : facesOf(o->shape))
        if (near(f) && shareBorder(f, borders, tol)) share = true;
      if (!share) continue;
      joined.push_back(id);
      for (const auto& f : facesOf(o->shape)) all.push_back(f);
    }
    const Object like = joined.empty() ? freshObject(doc) : *doc.get(joined.front());
    const auto shapes = sewn(all, tol);
    for (ObjectId id : joined) doc.remove(id);
    for (const auto& s : shapes) out.push_back(addAs(doc, like, s, "draw"));
    return out;
  }

  // Lines that now border a face are the face's; the rest of the new and touched ones stay lines.
  std::vector<ObjectId> keepLines() {
    std::vector<ObjectId> out;
    const auto loose = looseLines();
    std::vector<TopoDS_Edge> all = added;
    for (const auto& [id, edges] : loose) all.insert(all.end(), edges.begin(), edges.end());
    std::vector<TopoDS_Edge> borders;
    Bnd_Box box;
    for (const auto& e : all) BRepBndLib::Add(e, box);
    box.Enlarge(tol);
    for (ObjectId id : doc.objectIds()) {
      const auto o = doc.get(id);
      if (!plain(doc, *o) || !hasFaces(*o) || boxOf(o->shape).IsOut(box)) continue;
      for (const auto& e : edgesOf(o->shape)) borders.push_back(e);
    }
    auto bounds = [&](const TopoDS_Edge& e) { return onEdges(along(e, 0.5), borders, tol) && onEdges(along(e, 0.23), borders, tol); };
    std::vector<TopoDS_Edge> taken;  // lines already kept
    // Old lines: left alone unless part of them now borders a face.
    for (const auto& [id, edges] : loose) {
      std::vector<TopoDS_Edge> mine = edges, left;
      bool used = false;
      for (const auto& e : edges)
        if (bounds(e)) used = true;
      if (!used) {
        taken.insert(taken.end(), edges.begin(), edges.end());
        continue;
      }
      for (const auto& e : mine)
        if (!bounds(e)) left.push_back(e);
      const Object like = *doc.get(id);
      doc.remove(id);
      for (const auto& e : left) out.push_back(addAs(doc, like, e, "line")), taken.push_back(e);
    }
    // New edges, cut where they cross lines and borders.
    std::vector<TopoDS_Edge> cut = added;
    cut.insert(cut.end(), taken.begin(), taken.end());
    for (const auto& e : borders)
      if (!boxOf(e).IsOut(box)) cut.push_back(e);
    for (const auto& e : pieces(cut)) {
      if (lengthOf(e) < tol) continue;
      const Vec3 mid = along(e, 0.5), other = along(e, 0.23);
      if (!onEdges(mid, added, tol) || !onEdges(other, added, tol)) continue;
      if (bounds(e) || (onEdges(mid, taken, tol) && onEdges(other, taken, tol))) continue;
      out.push_back(addAs(doc, freshObject(doc), e, "line"));
      taken.push_back(e);
    }
    return out;
  }
};

TopoDS_Face faceAt(const Document& doc, ObjectId ref) {
  const auto o = doc.get(refObject(ref));
  if (!o || !hasFaces(*o) || o->block || o->subd) throw GeometryError("pick a flat face");
  const TopoDS_Shape s = isFaceRef(ref) ? shapeOfRef(doc, ref) : o->shape.get();
  const auto f = facesOf(s);
  if (f.size() != 1) throw GeometryError("pick one face");
  return f[0];
}

TopoDS_Shape joinedWalls(const TopoDS_Shape& s, const std::vector<TopoDS_Edge>& drawn, double tol) {
  ShapeUpgrade_UnifySameDomain u(s, true, true, false);
  // Edges drawn on a face stay; only the seams the push itself left are closed up.
  for (const auto& e : edgesOf(s))
    if (onEdges(along(e, 0.5), drawn, tol) && onEdges(along(e, 0.23), drawn, tol)) u.KeepShape(e);
  u.Build();
  return u.Shape();
}
// The edges of a shape that lie between two faces in one plane: somebody drew them.
std::vector<TopoDS_Edge> drawnEdges(const TopoDS_Shape& s, double tol) {
  TopTools_IndexedDataMapOfShapeListOfShape near;
  TopExp::MapShapesAndUniqueAncestors(s, TopAbs_EDGE, TopAbs_FACE, near);
  std::vector<TopoDS_Edge> out;
  for (int i = 1; i <= near.Extent(); ++i) {
    if (near(i).Extent() != 2) continue;
    BRepAdaptor_Surface a(TopoDS::Face(near(i).First())), b(TopoDS::Face(near(i).Last()));
    if (a.GetType() != GeomAbs_Plane || b.GetType() != GeomAbs_Plane) continue;
    if (faceInPlane(TopoDS::Face(near(i).Last()), planeThrough(occ::toVec(a.Plane().Location()), occ::toVec(a.Plane().Axis().Direction())), tol))
      out.push_back(TopoDS::Edge(near.FindKey(i)));
  }
  return out;
}

}  // namespace

// ---- outlines ------------------------------------------------------------------------------

std::vector<TopoDS_Edge> lineEdges(const std::vector<Vec3>& points, bool closed) {
  std::vector<TopoDS_Edge> out;
  const std::size_t n = points.size();
  for (std::size_t i = 0; i + (closed ? 0 : 1) < n; ++i) {
    const Vec3 a = points[i], b = points[(i + 1) % n];
    if ((b - a).length() > 1e-6) out.push_back(BRepBuilderAPI_MakeEdge(occ::P(a), occ::P(b)).Edge());
  }
  return out;
}

std::vector<TopoDS_Edge> rectangleEdges(const Plane& plane, const Vec3& corner, const Vec3& opposite) {
  const Vec3 d = opposite - corner;
  const double w = d.dot(plane.xAxis), h = d.dot(plane.yAxis);
  if (std::abs(w) < 1e-6 || std::abs(h) < 1e-6) return {};
  return lineEdges({corner, corner + plane.xAxis * w, corner + plane.xAxis * w + plane.yAxis * h, corner + plane.yAxis * h}, true);
}

std::vector<TopoDS_Edge> circleEdges(const Vec3& centre, const Vec3& normal, double radius) {
  if (radius < 1e-6) return {};
  const Plane p = planeThrough(centre, normal);
  return {BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(occ::P(centre), occ::D(p.normal()), occ::D(p.xAxis)), radius)).Edge()};
}

std::vector<TopoDS_Edge> polygonEdges(const Vec3& centre, const Vec3& normal, const Vec3& corner, int sides) {
  if (sides < 3 || (corner - centre).length() < 1e-6) return {};
  const Vec3 n = normal.normalized(), a = corner - centre - n * (corner - centre).dot(n), b = n.cross(a);
  std::vector<Vec3> pts;
  for (int i = 0; i < sides; ++i) {
    const double t = 2 * kPi * i / sides;
    pts.push_back(centre + a * std::cos(t) + b * std::sin(t));
  }
  return lineEdges(pts, true);
}

std::vector<TopoDS_Edge> arcEdges(const Vec3& start, const Vec3& end, const Vec3& through) {
  const Vec3 ab = end - start, ac = through - start;
  if (ab.length() < 1e-6) return {};
  if (ab.cross(ac).length() < 1e-6 * ab.length() * std::max(ac.length(), 1.0)) return lineEdges({start, end});
  GC_MakeArcOfCircle arc(occ::P(start), occ::P(through), occ::P(end));
  if (!arc.IsDone()) return lineEdges({start, end});
  return {BRepBuilderAPI_MakeEdge(arc.Value()).Edge()};
}

// ---- drawing -------------------------------------------------------------------------------

Drawn draw(Document& doc, const std::vector<TopoDS_Edge>& edges, const std::optional<Plane>& hint) {
  Drawn result;
  Work w{doc, tolOf(doc)};
  for (const auto& e : edges)
    if (!e.IsNull() && lengthOf(e) > w.tol) w.added.push_back(e);
  if (w.added.empty()) return result;
  for (const auto& e : w.added) BRepBndLib::Add(e, w.reach);
  // Around the lines that lead on from them too: an outline may close far from the last edge.
  for (const auto& [id, lines] : w.looseLines())
    for (const auto& e : lines) BRepBndLib::Add(e, w.reach);
  w.reach.Enlarge(w.tol);
  Step step(doc, "Draw");
  for (const Plane& p : w.planes(hint)) w.inOnePlane(p);
  result.objects = w.keepFaces();
  for (ObjectId id : w.keepLines()) result.objects.push_back(id);
  for (ObjectId id : w.touched)
    if (doc.get(id)) result.objects.push_back(id);
  result.faces = w.faces;
  step.commit();
  return result;
}

std::optional<Plane> facePlane(const Document& doc, ObjectId ref) {
  const auto o = doc.get(refObject(ref));
  if (!o || !hasFaces(*o) || o->block) return std::nullopt;
  const auto faces = facesOf(isFaceRef(ref) ? shapeOfRef(doc, ref) : o->shape.get());
  if (faces.size() != 1 || BRepAdaptor_Surface(faces[0]).GetType() != GeomAbs_Plane) return std::nullopt;
  Vec3 at, n;
  if (!outward(faces[0], at, n)) return std::nullopt;
  return planeThrough(at, n);
}

ObjectId pushPull(Document& doc, ObjectId ref, double distance, bool keep) {
  const TopoDS_Face face = faceAt(doc, ref);
  const ObjectId id = refObject(ref);
  const auto plane = facePlane(doc, ref);
  if (!plane) throw GeometryError("only a flat face can be pushed or pulled");
  const double tol = tolOf(doc);
  if (std::abs(distance) < tol) return id;
  const Vec3 by = plane->normal() * distance;
  const Object was = *doc.get(id);
  Step step(doc, "Push pull");
  if (was.kind() == GeomKind::Solid) {
    const TopoDS_Shape bar = BRepPrimAPI_MakePrism(face, occ::V(by)).Shape();
    TopoDS_Shape out = distance > 0 ? BRepAlgoAPI_Fuse(was.shape, bar).Shape() : BRepAlgoAPI_Cut(was.shape, bar).Shape();
    if (out.IsNull()) throw GeometryError("the face could not be pushed");
    if (!keep) {
      // The face that moved has no lines of its own to keep; those elsewhere on the solid do.
      out = joinedWalls(out, drawnEdges(was.shape, tol), tol);
    }
    std::vector<TopoDS_Shape> solids;
    for (TopExp_Explorer x(out, TopAbs_SOLID); x.More(); x.Next()) solids.push_back(x.Current());
    if (solids.empty()) throw GeometryError("nothing would be left of the solid");
    put(doc, id, solids[0], "pushpull");
    for (std::size_t i = 1; i < solids.size(); ++i) addAs(doc, was, solids[i], "pushpull");
  } else if (facesOf(was.shape).size() == 1) {
    TopoDS_Shape bar = BRepPrimAPI_MakePrism(face, occ::V(by)).Shape();
    for (TopExp_Explorer x(bar, TopAbs_SOLID); x.More(); x.Next()) {
      TopoDS_Solid s = TopoDS::Solid(x.Current());
      BRepLib::OrientClosedSolid(s);
      bar = s;
      break;
    }
    put(doc, id, bar, "pushpull");
  } else {
    TopoDS_Shape out = cmdutil::pushedOpenFace(was.shape, face, by, tolOf(doc) / 10);
    if (out.ShapeType() == TopAbs_SHELL) out = solidIfClosed(out);
    put(doc, id, out, "pushpull");
  }
  step.commit();
  return id;
}

Drawn offsetFace(Document& doc, ObjectId ref, double distance) {
  const TopoDS_Face face = faceAt(doc, ref);
  const auto plane = facePlane(doc, ref);
  if (!plane) throw GeometryError("only a flat face can be offset");
  if (std::abs(distance) < tolOf(doc)) return {};
  auto area = [](const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(s, p);
    return std::abs(p.Mass());
  };
  const TopoDS_Wire border = BRepTools::OuterWire(face);
  const double was = area(BRepBuilderAPI_MakeFace(border, true).Face());
  auto offset = [&](double d) -> TopoDS_Shape {
    BRepOffsetAPI_MakeOffset make;
    make.Init(GeomAbs_Intersection);
    make.AddWire(border);
    make.Perform(d);
    return make.IsDone() ? make.Shape() : TopoDS_Shape();
  };
  const bool inward = distance > 0;
  TopoDS_Shape line;
  for (double d : {-distance, distance}) {
    const TopoDS_Shape s = offset(d);
    if (s.IsNull() || edgesOf(s).empty()) continue;
    TopExp_Explorer x(s, TopAbs_WIRE);
    if (!x.More()) continue;
    const BRepBuilderAPI_MakeFace f(TopoDS::Wire(x.Current()), true);
    if (!f.IsDone()) continue;
    if ((area(f.Face()) < was) == inward) {
      line = s;
      break;
    }
  }
  if (line.IsNull()) throw GeometryError("the border cannot be offset that far");
  return draw(doc, edgesOf(line), *plane);
}

void removeFaces(Document& doc, const std::vector<ObjectId>& refs) {
  std::map<ObjectId, std::set<int>> picked;
  std::set<ObjectId> withEdges;
  for (ObjectId r : refs)
    if (isFaceRef(r)) picked[refObject(r)].insert(refFace(r));
    else if (isEdgeRef(r)) withEdges.insert(refObject(r));
  Step step(doc, "Erase");
  for (const auto& [id, gone] : picked) {
    const auto o = doc.get(id);
    if (!o || o->block) continue;
    const Object was = *o;
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(was.shape, TopAbs_FACE, all);
    std::vector<TopoDS_Face> left;
    for (int i = 1; i <= all.Extent(); ++i)
      if (!gone.count(i)) left.push_back(TopoDS::Face(all(i)));
    if (left.size() == std::size_t(all.Extent())) continue;
    if (!left.empty()) {
      const auto shapes = sewn(left, tolOf(doc));
      put(doc, id, shapes[0], "erase");
      for (std::size_t i = 1; i < shapes.size(); ++i) addAs(doc, was, shapes[i], "erase");
      continue;
    }
    doc.remove(id);
    if (withEdges.count(id)) continue;
    Object line = was;
    line.material.clear();
    for (const auto& e : edgesOf(was.shape)) addAs(doc, line, e, "line");
  }
  step.commit();
}

std::vector<ObjectId> copyParts(Document& doc, const std::vector<ObjectId>& refs, const Vec3& by) {
  gp_Trsf move;
  move.SetTranslation(gp_Vec(by.x, by.y, by.z));
  std::map<ObjectId, std::vector<ObjectId>> picked;
  bool anyFace = false;
  for (ObjectId r : refs)
    if (isFaceRef(r)) anyFace = true;
  for (ObjectId r : refs)
    if (anyFace ? isFaceRef(r) : isEdgeRef(r)) picked[refObject(r)].push_back(r);
  std::vector<ObjectId> made;
  Step step(doc, "Copy");
  for (const auto& [id, parts] : picked) {
    const auto o = doc.get(id);
    if (!o || o->block) continue;
    Object like = *o;
    if (anyFace) {
      std::vector<TopoDS_Face> faces;
      for (ObjectId r : parts) faces.push_back(TopoDS::Face(BRepBuilderAPI_Transform(TopoDS::Face(shapeOfRef(doc, r)), move, true).Shape()));
      for (const auto& shape : sewn(faces, tolOf(doc))) made.push_back(addAs(doc, like, shape, "copy"));
    } else {
      like.material.clear();
      for (ObjectId r : parts) made.push_back(addAs(doc, like, BRepBuilderAPI_Transform(shapeOfRef(doc, r), move, true).Shape(), "line"));
    }
  }
  step.commit();
  return made;
}

void erase(Document& doc, ObjectId ref) {
  const ObjectId id = refObject(ref);
  const auto o = doc.get(id);
  if (!o) return;
  if (!isEdgeRef(ref) || o->block) {
    doc.remove(id);
    return;
  }
  const double tol = tolOf(doc);
  const TopoDS_Edge edge = TopoDS::Edge(shapeOfRef(doc, ref));
  const Object was = *o;
  Step step(doc, "Erase");
  if (was.kind() == GeomKind::Curve) {
    const auto all = edgesOf(was.shape);
    doc.remove(id);
    for (const auto& e : all)
      if (!e.IsSame(edge)) addAs(doc, was, e, "line");
    step.commit();
    return;
  }
  TopTools_IndexedDataMapOfShapeListOfShape near;
  TopExp::MapShapesAndUniqueAncestors(was.shape, TopAbs_EDGE, TopAbs_FACE, near);
  if (!near.Contains(edge)) throw GeometryError("that edge is not there any more");
  const TopTools_ListOfShape& beside = near.FindFromKey(edge);
  if (beside.Extent() == 2) {
    ShapeUpgrade_UnifySameDomain u(was.shape, true, true, false);
    for (int i = 1; i <= near.Extent(); ++i) {
      bool both = near(i).Extent() == 2;
      for (const auto& f : near(i))
        if (!f.IsSame(beside.First()) && !f.IsSame(beside.Last())) both = false;
      if (!both) u.KeepShape(near.FindKey(i));
    }
    u.Build();
    TopoDS_Shape r = u.Shape();
    if (facesOf(r).size() < facesOf(was.shape).size()) {
      if (r.ShapeType() == TopAbs_SHELL && facesOf(r).size() == 1) r = facesOf(r)[0];
      put(doc, id, r, "erase");
      step.commit();
      return;
    }
  }
  // The faces beside the edge go; their other edges stay as lines.
  TopTools_IndexedMapOfShape gone;
  for (const auto& f : beside) gone.Add(f);
  std::vector<TopoDS_Face> left;
  std::vector<TopoDS_Edge> kept;
  for (const auto& f : facesOf(was.shape))
    if (!gone.Contains(f)) {
      left.push_back(f);
      for (const auto& e : edgesOf(f)) kept.push_back(e);
    }
  std::vector<TopoDS_Edge> lines;
  for (const auto& f : facesOf(was.shape))
    if (gone.Contains(f))
      for (const auto& e : edgesOf(f)) {
        const Vec3 mid = along(e, 0.5);
        if (onEdges(mid, {edge}, tol) || onEdges(mid, kept, tol) || onEdges(mid, lines, tol)) continue;
        lines.push_back(e);
      }
  doc.remove(id);
  if (!left.empty())
    for (const auto& s : sewn(left, tol)) addAs(doc, was, s, "erase");
  Object line = was;
  line.material.clear();
  for (const auto& e : lines) addAs(doc, line, e, "line");
  step.commit();
}

ObjectId followMe(Document& doc, ObjectId ref, ObjectId path) {
  const TopoDS_Face face = faceAt(doc, ref);
  const auto way = doc.get(path);
  if (!way || way->kind() != GeomKind::Curve) throw GeometryError("pick a line or curve to follow");
  BRepBuilderAPI_MakeWire make;
  TopTools_ListOfShape pieces;
  for (const auto& e : edgesOf(way->shape)) pieces.Append(e);
  make.Add(pieces);
  if (!make.IsDone()) throw GeometryError("the line to follow has to be one connected run");
  const TopoDS_Wire wire = make.Wire();
  BRepOffsetAPI_MakePipe pipe(wire, face);
  pipe.Build();
  if (!pipe.IsDone()) throw GeometryError("the face could not follow that line");
  TopoDS_Shape out = pipe.Shape();
  for (TopExp_Explorer x(out, TopAbs_SOLID); x.More(); x.Next()) {
    TopoDS_Solid s = TopoDS::Solid(x.Current());
    BRepLib::OrientClosedSolid(s);
    out = s;
    break;
  }
  const ObjectId id = refObject(ref);
  const Object was = *doc.get(id);
  Step step(doc, "Follow Me");
  const ObjectId made = addAs(doc, was, out, "followme");
  if (was.kind() == GeomKind::Surface) doc.remove(id);
  step.commit();
  return made;
}

ObjectId followMeRound(Document& doc, ObjectId ref, ObjectId pathRef) {
  const TopoDS_Face profile = faceAt(doc, ref), round = faceAt(doc, pathRef);
  if (profile.IsSame(round)) throw GeometryError("draw the shape to sweep first, apart from the face to go round");
  const auto standing = facePlane(doc, ref);
  if (!standing) throw GeometryError("the shape to sweep must be flat");
  const TopoDS_Wire border = BRepTools::OuterWire(round);
  GProp_GProps middle;
  BRepGProp::SurfaceProperties(profile, middle);
  const gp_Pnt at = middle.CentreOfMass();
  const Vec3 n = standing->normal(), centre{at.X(), at.Y(), at.Z()};
  std::vector<TopoDS_Edge> sides;
  for (BRepTools_WireExplorer x(border, round); x.More(); x.Next()) sides.push_back(x.Current());
  if (sides.empty()) throw GeometryError("that face has no border to follow");
  auto point = [](const gp_Pnt& p) { return Vec3{p.X(), p.Y(), p.Z()}; };
  auto from = [&](const TopoDS_Edge& e) { return point(BRep_Tool::Pnt(TopExp::FirstVertex(e, true))); };
  auto to = [&](const TopoDS_Edge& e) { return point(BRep_Tool::Pnt(TopExp::LastVertex(e, true))); };
  TopoDS_Shape swept;
  if (sides.size() == 1 && BRepAdaptor_Curve(sides[0]).GetType() == GeomAbs_Circle) {
    // Round a whole circle the sweep is a turn about its axis, wherever the shape stands.
    BRepPrimAPI_MakeRevol turn(profile, BRepAdaptor_Curve(sides[0]).Circle().Axis());
    if (!turn.IsDone()) throw GeometryError("the face could not go round that border");
    swept = turn.Shape();
  } else {
    // The side the shape stands across: a straight one running square to it, and nearest to it.
    int stands = -1;
    double along = 0, nearest = 1e300;
    for (std::size_t i = 0; i < sides.size(); ++i) {
      if (BRepAdaptor_Curve(sides[i]).GetType() != GeomAbs_Line) continue;
      const Vec3 a = from(sides[i]), run = to(sides[i]) - a;
      const double length = run.length();
      if (length < 1e-9) continue;
      const Vec3 dir = run * (1 / length);
      if (std::abs(dir.dot(n)) < 0.999) continue;
      const double t = (centre - a).dot(n) / dir.dot(n);
      if (t < -1e-6 || t > length + 1e-6) continue;
      const double d = (a + dir * t - centre).length();
      if (d < nearest) nearest = d, stands = int(i), along = t;
    }
    if (stands < 0) throw GeometryError("stand the shape across one of the straight edges of that face");
    const Vec3 a = from(sides[stands]), b = to(sides[stands]), half = a + (b - a) * 0.5;
    const Vec3 shift = (b - a) * (0.5 - along / (b - a).length());
    gp_Trsf move;
    move.SetTranslation(gp_Vec(shift.x, shift.y, shift.z));
    const TopoDS_Face stood = TopoDS::Face(BRepBuilderAPI_Transform(profile, move, true).Shape());
    // The way round starts in the middle of that side, so every corner is mitred alike. Sides
    // that run on in a straight line are joined up first.
    struct Side { Vec3 from, to; TopoDS_Edge edge; bool straight; };
    std::vector<Side> way{{half, b, {}, true}};
    for (std::size_t i = 1; i <= sides.size(); ++i) {
      const std::size_t k = (std::size_t(stands) + i) % sides.size();
      const bool last = i == sides.size();
      const bool straight = BRepAdaptor_Curve(sides[k]).GetType() == GeomAbs_Line;
      const Side next{from(sides[k]), last ? half : to(sides[k]), last ? TopoDS_Edge{} : sides[k], straight};
      Side& was = way.back();
      if (straight && was.straight && (was.to - was.from).normalized().dot((next.to - next.from).normalized()) > 0.999999)
        was.to = next.to, was.edge = {};
      else way.push_back(next);
    }
    BRepBuilderAPI_MakeWire make;
    for (const Side& side : way) {
      auto p = [](const Vec3& v) { return gp_Pnt(v.x, v.y, v.z); };
      if (side.straight) make.Add(BRepBuilderAPI_MakeEdge(p(side.from), p(side.to)).Edge());
      else make.Add(side.edge);
      if (!make.IsDone()) throw GeometryError("the border of that face could not be followed");
    }
    BRepOffsetAPI_MakePipeShell pipe(make.Wire());
    pipe.SetMode(false);
    pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
    pipe.Add(BRepTools::OuterWire(stood));
    if (!pipe.IsReady()) throw GeometryError("the face could not go round that border");
    pipe.Build();
    if (!pipe.IsDone() || !pipe.MakeSolid()) throw GeometryError("the face could not go round that border");
    swept = pipe.Shape();
  }
  for (TopExp_Explorer x(swept, TopAbs_SOLID); x.More(); x.Next()) {
    TopoDS_Solid solid = TopoDS::Solid(x.Current());
    BRepLib::OrientClosedSolid(solid);
    swept = solid;
    break;
  }
  if (!BRepCheck_Analyzer(swept).IsValid()) throw GeometryError("the face crosses itself going round that border: try a smaller one");
  // No line is left across the sides where the way round was started.
  ShapeUpgrade_UnifySameDomain whole(swept, true, true, false);
  whole.Build();
  if (BRepCheck_Analyzer(whole.Shape()).IsValid()) swept = whole.Shape();
  const ObjectId id = refObject(ref);
  const Object was = *doc.get(id);
  Step step(doc, "Follow Me");
  ObjectId made = id;
  if (was.kind() == GeomKind::Solid && refObject(pathRef) == id) {
    auto volume = [](const TopoDS_Shape& shape) {
      GProp_GProps p;
      BRepGProp::VolumeProperties(shape, p);
      return std::abs(p.Mass());
    };
    const bool inside = volume(BRepAlgoAPI_Common(was.shape, swept).Shape()) > 0.5 * volume(swept);
    const TopoDS_Shape out = inside ? BRepAlgoAPI_Cut(was.shape, swept).Shape() : BRepAlgoAPI_Fuse(was.shape, swept).Shape();
    TopExp_Explorer x(out, TopAbs_SOLID);
    if (!x.More()) throw GeometryError("nothing would be left of the solid");
    put(doc, id, x.Current(), "followme");
    for (x.Next(); x.More(); x.Next()) addAs(doc, was, x.Current(), "followme");
  } else {
    made = addAs(doc, was, swept, "followme");
    if (was.kind() == GeomKind::Surface) doc.remove(id);
  }
  step.commit();
  return made;
}

}  // namespace ak::pp
