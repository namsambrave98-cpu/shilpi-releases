// Holes in solids and polysurfaces: drill, cut from curves, and pick up an existing
// hole to move, copy, rotate, mirror or array it. See modelling.hpp.
#include <akriti/geometry.hpp>
#include <akriti/modelling.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <akriti/work.hpp>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepLProp_SLProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <Standard_Failure.hxx>

#include <cmath>
#include <set>

namespace ak::mdl {

using occ::D;
using occ::P;
using occ::V;
using occ::toVec;

namespace {

void require(bool ok, const char* msg) {
  if (!ok) throw GeometryError(msg);
}

double diagonal(const TopoDS_Shape& s) {
  Bnd_Box b;
  BRepBndLib::Add(s, b);
  if (b.IsVoid()) return 1000;
  return std::sqrt(b.SquareExtent());
}

bool hasSolid(const TopoDS_Shape& s) { return TopExp_Explorer(s, TopAbs_SOLID).More(); }

// The outward normal of a face at (or nearest to) a point.
Vec3 outwardNormal(const TopoDS_Face& f, const Vec3& p) {
  Handle(Geom_Surface) srf = BRep_Tool::Surface(f);
  GeomAPI_ProjectPointOnSurf proj(P(p), srf);
  require(proj.NbPoints() > 0, "the surface has no normal there");
  double u, v;
  proj.LowerDistanceParameters(u, v);
  GeomLProp_SLProps props(srf, u, v, 1, 1e-7);
  require(props.IsNormalDefined(), "the surface has no normal at that point");
  gp_Dir n = props.Normal();
  if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
  return toVec(n).normalized();
}

// The face of `s` nearest `p`, the point on it and its outward normal there.
TopoDS_Face faceAt(const TopoDS_Shape& s, const Vec3& p, Vec3& onFace, Vec3& outward) {
  TopoDS_Face best;
  double bestD = 1e300;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(P(p)).Vertex(), e.Current());
    if (!d.IsDone() || d.NbSolution() == 0) continue;
    if (d.Value() < bestD) {
      bestD = d.Value();
      best = TopoDS::Face(e.Current());
      onFace = toVec(d.PointOnShape2(1));
    }
  }
  require(!best.IsNull(), "no face near that point");
  outward = outwardNormal(best, onFace);
  return best;
}

TopoDS_Shape cut(const TopoDS_Shape& a, const TopoDS_Shape& tool) {
  // Set up first and built once: the two-shape constructor would already have run the cut.
  BRepAlgoAPI_Cut c;
  TopTools_ListOfShape args, tools;
  args.Append(a), tools.Append(tool);
  c.SetArguments(args), c.SetTools(tools);
  c.SetFuzzyValue(1e-6);
  c.SetRunParallel(true);
  c.SetNonDestructive(true);
  c.Build(work::Progress().range());
  work::check();
  require(c.IsDone() && !c.Shape().IsNull(), "the hole could not be cut");
  ShapeFix_Shape fix(c.Shape());
  fix.Perform();
  TopoDS_Shape out = fix.Shape();
  // A surface cut by a surface comes back wrapped; it is still one surface.
  if (a.ShapeType() == TopAbs_FACE && out.ShapeType() == TopAbs_COMPOUND) {
    TopoDS_Iterator it(out);
    if (it.More()) {
      const TopoDS_Shape first = it.Value();
      it.Next();
      if (!it.More()) out = first;
    }
  }
  return out;
}

double volumeOf(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g);
  return g.Mass();
}

// Sew faces into one shell; a solid when the shell is closed.
TopoDS_Shape sewFaces(const std::vector<TopoDS_Shape>& faces, bool wantSolid) {
  BRepBuilderAPI_Sewing sew(1e-4);
  for (auto& f : faces) sew.Add(f);
  sew.Perform(work::Progress().range());
  work::check();
  TopoDS_Shape r = sew.SewedShape();
  if (!wantSolid) return r;
  for (TopExp_Explorer e(r, TopAbs_SHELL); e.More(); e.Next()) {
    BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(e.Current()));
    if (!ms.IsDone()) continue;
    ShapeFix_Solid fix(ms.Solid());
    fix.Perform();
    TopoDS_Shape solid = fix.Solid();
    if (volumeOf(solid) < 0) solid.Reverse();
    return solid;
  }
  return r;
}

bool wireHasEdge(const TopoDS_Wire& w, const TopoDS_Shape& e) {
  for (TopExp_Explorer x(w, TopAbs_EDGE); x.More(); x.Next())
    if (x.Current().IsSame(e)) return true;
  return false;
}

// The inner wire of `f` holding edge `e`, or a null wire.
TopoDS_Wire innerWireWith(const TopoDS_Face& f, const TopoDS_Shape& e) {
  TopoDS_Wire outer = BRepTools::OuterWire(f);
  for (TopExp_Explorer x(f, TopAbs_WIRE); x.More(); x.Next()) {
    TopoDS_Wire w = TopoDS::Wire(x.Current());
    if (w.IsSame(outer)) continue;
    if (wireHasEdge(w, e)) return w;
  }
  return {};
}

// A face rebuilt on the same surface without some of its inner wires.
TopoDS_Face withoutWires(const TopoDS_Face& f, const std::vector<TopoDS_Wire>& drop) {
  Handle(Geom_Surface) srf = BRep_Tool::Surface(f);
  TopoDS_Wire outer = BRepTools::OuterWire(f);
  BRepBuilderAPI_MakeFace mf(srf, outer, true);
  for (TopExp_Explorer x(f, TopAbs_WIRE); x.More(); x.Next()) {
    TopoDS_Wire w = TopoDS::Wire(x.Current());
    if (w.IsSame(outer)) continue;
    bool skip = false;
    for (auto& d : drop) skip |= d.IsSame(w);
    if (!skip) mf.Add(w);
  }
  require(mf.IsDone(), "a face could not be rebuilt without the hole");
  TopoDS_Face r = mf.Face();
  ShapeFix_Face fix(r);
  fix.Perform();
  r = TopoDS::Face(fix.Face());
  r.Orientation(f.Orientation());
  return r;
}

TopoDS_Face capOf(const TopoDS_Face& f, const TopoDS_Wire& w) {
  BRepBuilderAPI_MakeFace mf(BRep_Tool::Surface(f), w, true);
  require(mf.IsDone(), "the hole's end could not be closed");
  ShapeFix_Face fix(mf.Face());
  fix.FixOrientationMode() = 1;
  fix.Perform();
  return TopoDS::Face(fix.Face());
}

}  // namespace

TopoDS_Shape drillCylinder(const TopoDS_Shape& s, const Vec3& pointOnSurface, double radius, double depth,
                           Vec3* centreOut, Vec3* dirOut, double pointAngle, const Vec3* along) {
  require(radius > 0, "the radius must be more than zero");
  Vec3 at, out;
  const TopoDS_Face face = faceAt(s, pointOnSurface, at, out);
  Vec3 dir = out * -1.0;
  if (along && along->length() > 1e-9) {
    dir = along->normalized();
    if (dir.dot(out) > 0) dir = -dir;   // into the surface, whichever way it was given
    require(-dir.dot(out) > 0.1, "that direction runs almost along the surface");
  }
  double big = diagonal(s) * 2 + 10;
  double len = depth > 0 ? depth : big;
  // Start a little outside the surface so the cut opens it cleanly. Inside a curve the surface
  // comes up round the centre, so the drill starts above the highest it gets under the circle,
  // or slivers would be left across the opening.
  double rise = 0;
  {
    ShapeAnalysis_Surface on(BRep_Tool::Surface(face));
    const Vec3 a = (std::abs(out.z) < 0.9 ? Vec3{0, 0, 1}.cross(out) : Vec3{1, 0, 0}.cross(out)).normalized();
    const Vec3 b = out.cross(a);
    for (int i = 0; i < 16; ++i) {
      const double t = 2 * M_PI * i / 16;
      const Vec3 q = at + (a * std::cos(t) + b * std::sin(t)) * radius;
      const gp_Pnt2d uv = on.ValueOfUV(P(q), 1e-7);
      rise = std::max(rise, (toVec(on.Surface()->Value(uv.X(), uv.Y())) - at).dot(out));
    }
    rise = std::min(rise * 1.6, radius);
  }
  double lead = std::max(radius, 1.0) * 0.05 + 1e-3 + rise;
  if (const double cos_ = -dir.dot(out); cos_ < 1 - 1e-9) lead += radius * std::sqrt(1 - cos_ * cos_) / cos_;   // a slanted drill starts further back
  gp_Ax2 ax(P(at - dir * lead), D(dir));
  TopoDS_Shape tool = BRepPrimAPI_MakeCylinder(ax, radius, len + lead).Shape();
  if (depth > 0 && pointAngle > 0 && pointAngle < 180) {   // the tip a twist drill leaves at the bottom
    const double tip = radius / std::tan(pointAngle * M_PI / 360);
    tool = BRepAlgoAPI_Fuse(tool, BRepPrimAPI_MakeCone(gp_Ax2(P(at + dir * len), D(dir)), radius, 0.0, tip).Shape()).Shape();
  }
  if (centreOut) *centreOut = at;
  if (dirOut) *dirOut = dir;
  return cut(s, tool);
}

TopoDS_Shape cutHoleFromCurves(const TopoDS_Shape& s, const std::vector<TopoDS_Shape>& curves, const Vec3& direction,
                               double depth, bool bothSides) {
  require(!curves.empty(), "pick closed curves for the hole");
  require(direction.length() > 1e-12, "the direction is not set");
  Vec3 dir = direction.normalized();
  double big = diagonal(s) * 2 + 10;
  for (auto& c : curves) big = std::max(big, diagonal(c) * 2 + 10);
  TopoDS_Shape out = s;
  for (auto& c : curves) {
    // A wire from the curve; it must be closed and flat to make a face.
    BRepBuilderAPI_MakeWire mw;
    for (TopExp_Explorer e(c, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
    require(mw.IsDone(), "a hole curve is not one connected curve");
    TopoDS_Wire w = mw.Wire();
    require(BRep_Tool::IsClosed(w), "a hole curve is not closed");
    BRepBuilderAPI_MakeFace mf(w, true);
    require(mf.IsDone(), "a hole curve is not flat");
    TopoDS_Face f = mf.Face();
    TopoDS_Shape tool;
    if (depth > 0 && !bothSides) {
      tool = BRepPrimAPI_MakePrism(f, V(dir * depth)).Shape();
    } else {
      // Through: from far behind to far ahead.
      gp_Trsf back;
      back.SetTranslation(V(dir * -big));
      TopoDS_Shape start = BRepBuilderAPI_Transform(f, back, true).Shape();
      tool = BRepPrimAPI_MakePrism(start, V(dir * (2 * big))).Shape();
    }
    out = cut(out, tool);
  }
  return out;
}

TopoDS_Shape placeHole(const TopoDS_Shape& s, const TopoDS_Shape& profile, const Vec3& base, const Vec3& target,
                       double depth, double turn, const Vec3& up) {
  Vec3 at, outward;
  faceAt(s, target, at, outward);
  // The profile is flat; turn its plane so it faces along the surface normal, base on the target.
  TopoDS_Shape c = profile;
  BRepBuilderAPI_MakeWire mw;
  for (TopExp_Explorer e(c, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
  require(mw.IsDone(), "the hole curve is not one connected curve");
  BRepBuilderAPI_MakeFace mf(mw.Wire(), true);
  require(mf.IsDone(), "the hole curve must be closed and flat");
  BRepAdaptor_Surface a(mf.Face());
  require(a.GetType() == GeomAbs_Plane, "the hole curve must be flat");
  gp_Pln pl = a.Plane();
  // Which way the profile's plane faces is the kernel's choice; take the side it was drawn on
  // (towards `up`), so that the hole is the curve as seen, never its mirror image.
  Vec3 n{pl.Axis().Direction().X(), pl.Axis().Direction().Y(), pl.Axis().Direction().Z()};
  const Vec3 see = std::abs(n.dot(up)) > 1e-6 ? up : std::abs(n.y) > 1e-6 ? Vec3{0, -1, 0} : Vec3{1, 0, 0};
  if (n.dot(see) < 0) n = -n;
  // One rule for the sideways direction of both, so a face turned the same way only moves the curve.
  auto sideways = [](const Vec3& z) {
    return (std::abs(z.z) < 0.9 ? Vec3{0, 0, 1}.cross(z) : Vec3{0, 1, 0}.cross(z)).normalized();
  };
  gp_Ax3 from(P(base), D(n), D(sideways(n)));
  gp_Ax3 to(P(at), D(outward), D(sideways(outward)));
  gp_Trsf t;
  t.SetDisplacement(from, to);   // carries the drawn profile onto the surface
  gp_Trsf spin;
  spin.SetRotation(gp_Ax1(P(at), D(outward)), turn);
  TopoDS_Shape placed = BRepBuilderAPI_Transform(c, spin * t, true).Shape();
  return cutHoleFromCurves(s, {placed}, outward * -1.0, depth, depth <= 0);
}

TopoDS_Shape revolvedHole(const TopoDS_Shape& s, const TopoDS_Shape& profile, const Vec3& axisStart, const Vec3& axisEnd,
                          const Vec3& target) {
  Vec3 axis = axisEnd - axisStart;
  require(axis.length() > 1e-9, "the axis needs two different points");
  Vec3 at, outward;
  faceAt(s, target, at, outward);
  // The profile drawn beside its axis, revolved into a drill shape; the axis start goes
  // on the surface and the axis points into the solid.
  BRepBuilderAPI_MakeWire mw;
  for (TopExp_Explorer e(profile, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
  require(mw.IsDone(), "the profile is not one connected curve");
  TopoDS_Wire w = mw.Wire();
  TopoDS_Shape body;
  if (BRep_Tool::IsClosed(w)) {
    BRepBuilderAPI_MakeFace mf(w, true);
    require(mf.IsDone(), "the profile must be flat");
    body = BRepPrimAPI_MakeRevol(mf.Face(), gp_Ax1(P(axisStart), D(axis.normalized()))).Shape();
  } else {
    // An open profile: close it with its ends brought onto the axis.
    TopoDS_Vertex v1, v2;
    TopExp::Vertices(w, v1, v2);
    Vec3 a = toVec(BRep_Tool::Pnt(v1)), b = toVec(BRep_Tool::Pnt(v2));
    Vec3 u = axis.normalized();
    Vec3 pa = axisStart + u * (a - axisStart).dot(u), pb = axisStart + u * (b - axisStart).dot(u);
    BRepBuilderAPI_MakeWire closeW(w);
    if ((b - pb).length() > 1e-7) closeW.Add(BRepBuilderAPI_MakeEdge(P(b), P(pb)).Edge());
    if ((pb - pa).length() > 1e-7) closeW.Add(BRepBuilderAPI_MakeEdge(P(pb), P(pa)).Edge());
    if ((pa - a).length() > 1e-7) closeW.Add(BRepBuilderAPI_MakeEdge(P(pa), P(a)).Edge());
    require(closeW.IsDone(), "the profile could not be closed against the axis");
    BRepBuilderAPI_MakeFace mf(closeW.Wire(), true);
    require(mf.IsDone(), "the profile and axis must lie in one plane");
    body = BRepPrimAPI_MakeRevol(mf.Face(), gp_Ax1(P(axisStart), D(u))).Shape();
  }
  gp_Ax3 from(P(axisStart), D(axis.normalized()));
  gp_Ax3 to(P(at), D(outward * -1.0));
  gp_Trsf t;
  t.SetDisplacement(from, to);   // carries the drawn profile onto the surface
  TopoDS_Shape tool = BRepBuilderAPI_Transform(body, t, true).Shape();
  return cut(s, tool);
}

HoleParts takeHole(const TopoDS_Shape& s, const TopoDS_Shape& edge) {
  const char* stage = "finding the hole";
  try {
  TopTools_IndexedDataMapOfShapeListOfShape edgeFaces;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
  TopoDS_Shape e;
  for (int i = 1; i <= edgeFaces.Extent(); ++i)
    if (edgeFaces.FindKey(i).IsSame(edge)) e = edgeFaces.FindKey(i);
  require(!e.IsNull(), "that edge is not on this object");
  // The face the hole pierces holds the picked edge in one of its inner wires.
  TopoDS_Face pierced;
  TopoDS_Wire rim;
  for (const auto& f : edgeFaces.FindFromKey(e)) {
    TopoDS_Wire w = innerWireWith(TopoDS::Face(f), e);
    if (!w.IsNull()) pierced = TopoDS::Face(f), rim = w;
  }
  require(!pierced.IsNull(), "pick an edge round the rim of a hole");
  // Walk across the hole's walls; stop at faces that hold the walls in an inner wire.
  TopTools_IndexedMapOfShape walls;
  std::vector<std::pair<TopoDS_Face, TopoDS_Wire>> pierces{{pierced, rim}};
  std::vector<TopoDS_Face> todo;
  for (TopExp_Explorer x(rim, TopAbs_EDGE); x.More(); x.Next())
    for (const auto& f : edgeFaces.FindFromKey(x.Current()))
      if (!f.IsSame(pierced) && !walls.Contains(f)) walls.Add(f), todo.push_back(TopoDS::Face(f));
  int faceCount = 0;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) ++faceCount;
  while (!todo.empty()) {
    TopoDS_Face f = todo.back();
    todo.pop_back();
    for (TopExp_Explorer x(f, TopAbs_EDGE); x.More(); x.Next()) {
      for (const auto& n : edgeFaces.FindFromKey(x.Current())) {
        if (n.IsSame(f) || walls.Contains(n)) continue;
        bool known = false;
        for (auto& [pf, pw] : pierces) known |= pf.IsSame(n) && wireHasEdge(pw, x.Current());
        if (known) continue;
        TopoDS_Wire inner = innerWireWith(TopoDS::Face(n), x.Current());
        if (!inner.IsNull()) {
          pierces.push_back({TopoDS::Face(n), inner});
          continue;
        }
        walls.Add(n);
        todo.push_back(TopoDS::Face(n));
      }
    }
    require(walls.Extent() < faceCount, "that edge does not bound a hole");
  }
  // A hole in a single flat surface has no walls: it is the flat piece inside its rim.
  if (walls.Extent() == 0) {
    require(BRepAdaptor_Surface(pierced).GetType() == GeomAbs_Plane, "that edge does not bound a hole");
    HoleParts flat;
    flat.hole = capOf(pierced, rim);
    std::vector<TopoDS_Shape> kept;
    for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next())
      kept.push_back(x.Current().IsSame(pierced) ? TopoDS_Shape(withoutWires(pierced, {rim})) : x.Current());
    flat.filled = kept.size() == 1 ? kept.front() : sewFaces(kept, false);
    GProp_GProps m;
    BRepGProp::LinearProperties(rim, m);
    flat.rimCentre = toVec(m.CentreOfMass());
    flat.direction = outwardNormal(pierced, flat.rimCentre) * -1.0;
    return flat;
  }
  // The hole as a solid of its own: the walls closed by caps on the pierced faces.
  stage = "closing the hole into a solid";
  std::vector<TopoDS_Shape> toolFaces;
  for (int i = 1; i <= walls.Extent(); ++i) toolFaces.push_back(walls(i));
  for (auto& [pf, pw] : pierces) toolFaces.push_back(capOf(pf, pw));
  HoleParts parts;
  parts.hole = sewFaces(toolFaces, true);
  require(parts.hole.ShapeType() == TopAbs_SOLID, "the hole could not be closed into a solid");
  // The object with the hole filled in.
  stage = "filling the hole in";
  std::vector<TopoDS_Shape> filled;
  std::set<int> piercedDone;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    if (walls.Contains(x.Current())) continue;
    std::vector<TopoDS_Wire> drop;
    for (auto& [pf, pw] : pierces)
      if (pf.IsSame(x.Current())) drop.push_back(pw);
    filled.push_back(drop.empty() ? x.Current() : TopoDS_Shape(withoutWires(TopoDS::Face(x.Current()), drop)));
  }
  parts.filled = sewFaces(filled, hasSolid(s));
  // Where the hole is: the middle of the rim, and the direction into the object.
  stage = "finding the hole's direction";
  GProp_GProps g;
  BRepGProp::LinearProperties(rim, g);
  parts.rimCentre = toVec(g.CentreOfMass());
  TopoDS_Vertex v1, v2;
  TopExp_Explorer firstEdge(rim, TopAbs_EDGE);
  Vec3 onRim = parts.rimCentre;
  if (firstEdge.More()) {
    TopExp::Vertices(TopoDS::Edge(firstEdge.Current()), v1, v2);
    if (!v1.IsNull()) onRim = toVec(BRep_Tool::Pnt(v1));
  }
  parts.direction = outwardNormal(pierced, onRim) * -1.0;
  return parts;
  } catch (const Standard_Failure& f) {
    throw GeometryError(std::string("the kernel failed while ") + stage + ": " + f.GetMessageString());
  }
}

TopoDS_Shape cutHole(const TopoDS_Shape& s, const TopoDS_Shape& hole) { return cut(s, hole); }

TopoDS_Shape untrimHoles(const TopoDS_Shape& s) {
  // Every face rebuilt from its outer boundary only.
  TopoDS_Compound out;
  BRep_Builder b;
  b.MakeCompound(out);
  int n = 0;
  std::vector<TopoDS_Shape> faces;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    TopoDS_Face f = TopoDS::Face(x.Current());
    std::vector<TopoDS_Wire> inner;
    TopoDS_Wire outer = BRepTools::OuterWire(f);
    for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next())
      if (!w.Current().IsSame(outer)) inner.push_back(TopoDS::Wire(w.Current()));
    n += int(inner.size());
    faces.push_back(inner.empty() ? TopoDS_Shape(f) : TopoDS_Shape(withoutWires(f, inner)));
  }
  require(n > 0, "there are no holes in that surface");
  if (faces.size() == 1) return faces[0];
  return sewFaces(faces, false);
}

}  // namespace ak::mdl
