#include <akriti/flat.hpp>
#include <akriti/parts/region.hpp>

#include <ElSLib.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <gp_Pnt2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_CurveRepresentation.hxx>
#include <BRep_ListIteratorOfListOfCurveRepresentation.hxx>
#include <BRep_ListOfCurveRepresentation.hxx>
#include <BRep_TEdge.hxx>
#include <BRep_TFace.hxx>
#include <BRep_TVertex.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ak::flat {
namespace {

constexpr double kUsual = 1e-7;   // the tolerance that all but a few shapes have everywhere
constexpr double kClose = 1e-7;   // how far a corner may lie from the line or plane it belongs to, mm
enum State : std::uint8_t { Reversed = 1, Closed = 2, Odd = 128 };

// Only what goes forwards or backwards.
std::uint8_t stateOf(const TopoDS_Shape& s) {
  if (s.TShape()->Infinite()) return Odd;
  const auto o = s.Orientation();
  if (o != TopAbs_FORWARD && o != TopAbs_REVERSED) return Odd;
  return std::uint8_t((o == TopAbs_REVERSED ? Reversed : 0) | (s.TShape()->Closed() ? Closed : 0));
}

// Where something stands that is used in several places: the far end of an extruded solid is the near one once more.
bool rigid(const TopLoc_Location& at) {
  if (at.IsIdentity()) return true;
  const gp_Trsf t = at.Transformation();
  return !t.IsNegative() && std::abs(t.ScaleFactor() - 1) < 1e-14;
}

// A number for each part that is another one, or the same at another place.
class Numbers {
 public:
  std::pair<std::uint32_t, bool> of(const TopoDS_Shape& s, std::size_t next) {
    auto& here = known_[s.TShape().get()];
    for (auto& [at, n] : here)
      if (at == s.Location()) return {n, false};
    here.emplace_back(s.Location(), std::uint32_t(next));
    return {std::uint32_t(next), true};
  }

 private:
  std::unordered_map<const void*, std::vector<std::pair<TopLoc_Location, std::uint32_t>>> known_;
};

}  // namespace

std::shared_ptr<const Solid> Solid::of(const TopoDS_Shape& shape) {
  if (shape.IsNull() || shape.ShapeType() != TopAbs_SOLID || !shape.Location().IsIdentity()) return nullptr;
  auto out = std::make_shared<Solid>();
  Solid& s = *out;
  s.state_ = stateOf(shape);
  if (s.state_ & Odd) return nullptr;
  Numbers pointOf, edgeOf, faceOf;
  std::vector<float> tp, te, tf;
  auto corner = [&](const TopoDS_Shape& v) -> std::int64_t {
    if (v.ShapeType() != TopAbs_VERTEX || !rigid(v.Location())) return -1;
    const auto [n, fresh] = pointOf.of(v, s.points_.size());
    if (fresh) {
      const auto t = Handle(BRep_TVertex)::DownCast(v.TShape());
      if (t.IsNull() || !t->Points().IsEmpty()) return -1;
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v));
      s.points_.push_back({p.X(), p.Y(), p.Z()}), tp.push_back(float(t->Tolerance()));
    }
    return n;
  };
  auto edge = [&](const TopoDS_Shape& e) -> std::int64_t {
    const auto [number, fresh] = edgeOf.of(e, s.edges_.size());
    if (!fresh) return number;
    const auto t = Handle(BRep_TEdge)::DownCast(e.TShape());
    if (t.IsNull() || t->Degenerated() || !t->SameParameter() || !t->SameRange()) return -1;
    // One straight line, and at most what goes without saying: its place in each flat face, and triangles.
    std::uint8_t smooth = 0;
    for (BRep_ListIteratorOfListOfCurveRepresentation i(t->Curves()); i.More(); i.Next()) {
      const auto& r = i.Value();
      if (r->IsCurveOnClosedSurface() || (r->IsRegularity() && smooth)) return -1;
      if (r->IsRegularity()) smooth = std::uint8_t(1 + int(r->Continuity()));
    }
    TopLoc_Location at;
    double f, l;
    const auto line = Handle(Geom_Line)::DownCast(BRep_Tool::Curve(TopoDS::Edge(e), at, f, l));
    if (line.IsNull() || !rigid(at) || !(l - f > 1e-6) || l - f > 1e9) return -1;
    std::int64_t ends[2] = {-1, -1};
    bool turned = false;
    int n = 0;
    for (TopoDS_Iterator i(e.Oriented(TopAbs_FORWARD)); i.More(); i.Next(), ++n) {
      const auto o = i.Value().Orientation();
      if (n > 1 || (o != TopAbs_FORWARD && o != TopAbs_REVERSED)) return -1;
      const int k = o == TopAbs_REVERSED;
      if (!n) turned = k;
      if (ends[k] >= 0 || (ends[k] = corner(i.Value())) < 0) return -1;
    }
    if (n != 2 || ends[0] < 0 || ends[1] < 0 || ends[0] == ends[1]) return -1;
    const Point &a = s.points_[std::size_t(ends[0])], &b = s.points_[std::size_t(ends[1])];
    const gp_Pnt pa(a.x, a.y, a.z), pb(b.x, b.y, b.z);
    const gp_Trsf place = at.Transformation();
    if (line->Value(f).Transformed(place).Distance(pa) > kClose || line->Value(l).Transformed(place).Distance(pb) > kClose) return -1;
    s.edges_.push_back({std::uint32_t(ends[0]), std::uint32_t(ends[1]), f, turned, smooth}), te.push_back(float(t->Tolerance()));
    return number;
  };
  for (TopoDS_Iterator shells(shape.Oriented(TopAbs_FORWARD)); shells.More(); shells.Next()) {
    const TopoDS_Shape& shell = shells.Value();
    const std::uint8_t ss = stateOf(shell);
    if (shell.ShapeType() != TopAbs_SHELL || ss & Odd) return nullptr;
    s.shells_.push_back(std::uint32_t(s.faces_.size())), s.shellState_.push_back(ss);
    for (TopoDS_Iterator faces(shell.Oriented(TopAbs_FORWARD)); faces.More(); faces.Next()) {
      const TopoDS_Shape& face = faces.Value();
      const std::uint8_t fs = stateOf(face);
      if (face.ShapeType() != TopAbs_FACE || fs & Odd || !faceOf.of(face, 0).second) return nullptr;
      const auto t = Handle(BRep_TFace)::DownCast(face.TShape());
      if (t.IsNull() || t->NaturalRestriction() || !rigid(face.Location() * t->Location())) return nullptr;
      const auto plane = Handle(Geom_Plane)::DownCast(t->Surface());
      if (plane.IsNull() || plane->DynamicType() != STANDARD_TYPE(Geom_Plane)) return nullptr;
      const gp_Ax3 ax = plane->Position().Transformed((face.Location() * t->Location()).Transformation());
      const gp_Pnt o = ax.Location();
      const gp_Dir n = ax.Direction(), x = ax.XDirection();
      s.faces_.push_back({{o.X(), o.Y(), o.Z()}, {n.X(), n.Y(), n.Z()}, {x.X(), x.Y(), x.Z()}, !ax.Direct(), bool(fs & Reversed), bool((fs ^ ss ^ s.state_) & Reversed), std::uint32_t(s.wires_.size())});
      tf.push_back(float(t->Tolerance()));
      for (TopoDS_Iterator wires(face.Oriented(TopAbs_FORWARD)); wires.More(); wires.Next()) {
        const TopoDS_Shape& wire = wires.Value();
        const std::uint8_t ws = stateOf(wire);
        if (wire.ShapeType() != TopAbs_WIRE || ws & Odd) return nullptr;
        s.wires_.push_back({std::uint32_t(s.uses_.size()), ws});
        for (TopoDS_Iterator edges(wire.Oriented(TopAbs_FORWARD)); edges.More(); edges.Next()) {
          const TopoDS_Shape& e = edges.Value();
          const auto way = e.Orientation();
          if (e.ShapeType() != TopAbs_EDGE || (way != TopAbs_FORWARD && way != TopAbs_REVERSED)) return nullptr;
          const std::int64_t k = edge(e);
          if (k < 0) return nullptr;
          for (std::uint32_t c : {s.edges_[std::size_t(k)].a, s.edges_[std::size_t(k)].b}) {
            const Point& p = s.points_[c];
            if (std::abs((p.x - o.X()) * n.X() + (p.y - o.Y()) * n.Y() + (p.z - o.Z()) * n.Z()) > std::max(kClose, double(tp[c]))) return nullptr;
          }
          s.uses_.push_back(std::uint32_t(k) * 2 + (way == TopAbs_REVERSED));
        }
      }
    }
  }
  if (s.faces_.empty() || s.faces_.size() > 20000) return nullptr;
  // Each of these is looked up among all faces when the solid is made: with a great many that takes too long.
  const auto smooth = std::count_if(s.edges_.begin(), s.edges_.end(), [](const Edge& e) { return e.smooth != 0; });
  if (std::size_t(smooth) * s.uses_.size() > 20000000) return nullptr;
  for (std::size_t i = 0; i < s.edges_.size(); ++i)
    if (s.edges_[i].smooth && s.beside(i).size() != 2) return nullptr;
  const float usual = float(kUsual);
  auto same = [&](const std::vector<float>& t) { return std::all_of(t.begin(), t.end(), [&](float v) { return v == usual; }); };
  if (!same(tp) || !same(te) || !same(tf)) {
    s.tolerances_ = std::move(tp);
    s.tolerances_.insert(s.tolerances_.end(), te.begin(), te.end());
    s.tolerances_.insert(s.tolerances_.end(), tf.begin(), tf.end());
  }
  auto fit = [](auto&... v) { (v.shrink_to_fit(), ...); };
  fit(s.points_, s.edges_, s.faces_, s.wires_, s.uses_, s.shells_, s.shellState_, s.tolerances_);
  return out;
}

std::vector<std::uint32_t> Solid::beside(std::size_t edge) const {
  std::vector<std::uint32_t> out;
  for (std::size_t f = 0; f < faces_.size(); ++f) {
    const std::size_t end = f + 1 < faces_.size() ? faces_[f + 1].wires : wires_.size();
    for (std::size_t u = wires_[faces_[f].wires].edges; u < (end < wires_.size() ? wires_[end].edges : uses_.size()); ++u)
      if (uses_[u] / 2 == edge && (out.empty() || out.back() != f)) out.push_back(std::uint32_t(f));
  }
  return out;
}

TopoDS_Shape Solid::shape() const {
  const BRep_Builder build;
  auto tolerance = [&](std::size_t i) { return tolerances_.empty() ? kUsual : double(tolerances_[i]); };
  auto dress = [](TopoDS_Shape& s, std::uint8_t state) {
    s.Closed(state & Closed);
    s.Orientation(state & Reversed ? TopAbs_REVERSED : TopAbs_FORWARD);
  };
  std::vector<TopoDS_Vertex> corners(points_.size());
  for (std::size_t i = 0; i < points_.size(); ++i) build.MakeVertex(corners[i], gp_Pnt(points_[i].x, points_[i].y, points_[i].z), tolerance(i));
  std::vector<TopoDS_Edge> edges(edges_.size());
  for (std::size_t i = 0; i < edges_.size(); ++i) {
    const Edge& e = edges_[i];
    const Point &a = points_[e.a], &b = points_[e.b];
    const gp_Vec along(b.x - a.x, b.y - a.y, b.z - a.z);
    const double length = along.Magnitude();
    const gp_Dir d(along);
    const gp_Pnt from(a.x - d.X() * e.first, a.y - d.Y() * e.first, a.z - d.Z() * e.first);
    build.MakeEdge(edges[i], new Geom_Line(from, d), tolerance(points_.size() + i));
    const TopoDS_Shape pa = corners[e.a].Oriented(TopAbs_FORWARD), pb = corners[e.b].Oriented(TopAbs_REVERSED);
    build.Add(edges[i], e.turned ? pb : pa);
    build.Add(edges[i], e.turned ? pa : pb);
    build.Range(edges[i], e.first, e.first + length);
  }
  std::vector<TopoDS_Face> made;
  TopoDS_Solid solid;
  build.MakeSolid(solid);
  for (std::size_t s = 0; s < shells_.size(); ++s) {
    TopoDS_Shell shell;
    build.MakeShell(shell);
    for (std::size_t f = shells_[s]; f < (s + 1 < shells_.size() ? shells_[s + 1] : faces_.size()); ++f) {
      const Face& q = faces_[f];
      gp_Ax3 ax(gp_Pnt(q.at[0], q.at[1], q.at[2]), gp_Dir(q.normal[0], q.normal[1], q.normal[2]), gp_Dir(q.x[0], q.x[1], q.x[2]));
      if (q.left) ax.YReverse();
      TopoDS_Face face;
      build.MakeFace(face, new Geom_Plane(ax), tolerance(points_.size() + edges_.size() + f));
      for (std::size_t w = q.wires; w < (f + 1 < faces_.size() ? faces_[f + 1].wires : wires_.size()); ++w) {
        TopoDS_Wire wire;
        build.MakeWire(wire);
        for (std::size_t u = wires_[w].edges; u < (w + 1 < wires_.size() ? wires_[w + 1].edges : uses_.size()); ++u)
          build.Add(wire, edges[uses_[u] / 2].Oriented(uses_[u] & 1 ? TopAbs_REVERSED : TopAbs_FORWARD));
        dress(wire, wires_[w].state);
        build.Add(face, wire);
      }
      // Where each edge lies in the plane: booleans and checks would have to work it out every time.
      const gp_Pln plane(ax);
      const std::size_t last = f + 1 < faces_.size() ? faces_[f + 1].wires : wires_.size();
      for (std::size_t u = wires_[q.wires].edges; u < (last < wires_.size() ? wires_[last].edges : uses_.size()); ++u) {
        const Edge& e = edges_[uses_[u] / 2];
        const Point &a = points_[e.a], &b = points_[e.b];
        double u0, v0, u1, v1;
        ElSLib::Parameters(plane, gp_Pnt(a.x, a.y, a.z), u0, v0), ElSLib::Parameters(plane, gp_Pnt(b.x, b.y, b.z), u1, v1);
        const gp_Dir2d way(u1 - u0, v1 - v0);
        build.UpdateEdge(edges[uses_[u] / 2], new Geom2d_Line(gp_Pnt2d(u0 - way.X() * e.first, v0 - way.Y() * e.first), way), face, 0);
      }
      face.Orientation(q.reversed ? TopAbs_REVERSED : TopAbs_FORWARD);
      build.Add(shell, face);
      made.push_back(face);
    }
    dress(shell, shellState_[s]);
    build.Add(solid, shell);
  }
  dress(solid, state_);
  for (std::size_t i = 0; i < edges_.size(); ++i)
    if (edges_[i].smooth) {
      const auto f = beside(i);
      build.Continuity(edges[i], made[f[0]], made[f[1]], GeomAbs_Shape(edges_[i].smooth - 1));
    }
  return solid;
}

BBox Solid::box(const TopLoc_Location& at) const {
  BBox b;
  if (at.IsIdentity()) {
    for (const Point& p : points_) b.add({p.x, p.y, p.z});
    return b;
  }
  const gp_Trsf t = at.Transformation();
  for (const Point& p : points_) {
    const gp_Pnt q = gp_Pnt(p.x, p.y, p.z).Transformed(t);
    b.add({q.X(), q.Y(), q.Z()});
  }
  return b;
}

double Solid::areaOf(std::size_t face) const {
  // Holes run the other way round, so they come off by themselves.
  const std::size_t end = face + 1 < faces_.size() ? faces_[face + 1].wires : wires_.size();
  const Face& q = faces_[face];
  const Vec3 o{q.at[0], q.at[1], q.at[2]};
  Vec3 sum;
  for (std::size_t u = wires_[q.wires].edges; u < (end < wires_.size() ? wires_[end].edges : uses_.size()); ++u) {
    const Edge& e = edges_[uses_[u] / 2];
    const Point &a = points_[uses_[u] & 1 ? e.b : e.a], &b = points_[uses_[u] & 1 ? e.a : e.b];
    sum = sum + (Vec3{a.x, a.y, a.z} - o).cross(Vec3{b.x, b.y, b.z} - o);
  }
  return sum.length() / 2;
}

double Solid::area() const {
  double a = 0;
  for (std::size_t f = 0; f < faces_.size(); ++f) a += areaOf(f);
  return a;
}

double Solid::volume() const {
  // Pyramids from one of its own corners: far from the origin nothing is lost.
  const Vec3 tip{points_[0].x, points_[0].y, points_[0].z};
  double v = 0;
  for (std::size_t f = 0; f < faces_.size(); ++f) v += (Vec3{faces_[f].at[0], faces_[f].at[1], faces_[f].at[2]} - tip).dot(outward(faces_[f])) * areaOf(f);
  return v / 3;
}

std::size_t Solid::bytes() const {
  auto of = [](const auto&... v) { return ((v.capacity() * sizeof v[0]) + ...); };
  return sizeof *this + of(points_, edges_, faces_, wires_, uses_, shells_, shellState_, tolerances_);
}

bool Solid::pieces(std::size_t f, std::vector<std::uint32_t>& of, std::vector<std::array<int, 3>>& triangles) const {
  of.clear(), triangles.clear();
  const Face& q = faces_[f];
  const Vec3 o{q.at[0], q.at[1], q.at[2]}, x{q.x[0], q.x[1], q.x[2]}, n{q.normal[0], q.normal[1], q.normal[2]};
  const Vec3 y = n.cross(x);                           // whatever the plane's own hand: n stays towards the reader
  auto flat = [&](std::uint32_t c) {
    const Vec3 v = Vec3{points_[c].x, points_[c].y, points_[c].z} - o;
    return parts::P2{v.dot(x), v.dot(y)};
  };
  std::vector<std::pair<std::uint32_t, std::uint32_t>> ways;
  std::vector<std::vector<std::uint32_t>> loops;
  for (std::size_t w = q.wires; w < (f + 1 < faces_.size() ? faces_[f + 1].wires : wires_.size()); ++w) {
    ways.clear();
    for (std::size_t u = wires_[w].edges; u < (w + 1 < wires_.size() ? wires_[w + 1].edges : uses_.size()); ++u) {
      const Edge& e = edges_[uses_[u] / 2];
      ways.push_back(uses_[u] & 1 ? std::pair{e.b, e.a} : std::pair{e.a, e.b});
    }
    // One after the other, whatever order they are kept in.
    while (!ways.empty()) {
      std::vector<std::uint32_t> loop{ways.front().first};
      std::uint32_t at = ways.front().second;
      ways.erase(ways.begin());
      while (at != loop.front()) {
        const auto next = std::find_if(ways.begin(), ways.end(), [&](const auto& k) { return k.first == at; });
        if (next == ways.end()) break;                 // not closed: the check of the area finds it
        loop.push_back(at), at = next->second;
        ways.erase(next);
      }
      loops.push_back(std::move(loop));
    }
  }
  if (loops.empty()) return true;
  parts::Piece piece;
  std::vector<parts::Loop> flats;
  std::vector<double> areas;
  for (auto& l : loops) {
    parts::Loop& p = flats.emplace_back();
    for (auto c : l) p.push_back(flat(c));
    areas.push_back(std::abs(parts::area(p)));
  }
  const std::size_t outer = std::size_t(std::max_element(areas.begin(), areas.end()) - areas.begin());
  double should = areas[outer];
  of = loops[outer], piece.outer = flats[outer];
  for (std::size_t i = 0; i < loops.size(); ++i)
    if (i != outer) piece.holes.push_back(flats[i]), of.insert(of.end(), loops[i].begin(), loops[i].end()), should -= areas[i];
  const parts::Triangles t = parts::triangulate(piece);
  double is = 0;
  for (auto& k : t.tris) {
    const parts::P2 &a = t.points[std::size_t(k[0])], &b = t.points[std::size_t(k[1])], &c = t.points[std::size_t(k[2])];
    is += std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
    triangles.push_back({int(k[0]), int(k[1]), int(k[2])});
  }
  return t.points.size() == of.size() && std::abs(is - should) <= 1e-6 * std::max(areas[outer], 1e-9);
}

void Solid::addFaces(DisplayMesh& m) const {
  m.positions.clear(), m.normals.clear(), m.indices.clear(), m.triangleFace.clear();
  const std::size_t corners = uses_.size();
  m.positions.reserve(corners * 3), m.normals.reserve(corners * 3), m.indices.reserve(corners * 3), m.triangleFace.reserve(corners);
  std::vector<std::uint32_t> of;                       // the corners in hand, in the order of the piece's points
  std::vector<std::array<int, 3>> tris;
  for (std::size_t f = 0; f < faces_.size(); ++f) {
    if (!pieces(f, of, tris)) {                        // the caller takes the long way
      m.positions.clear(), m.normals.clear(), m.indices.clear(), m.triangleFace.clear();
      return;
    }
    const Vec3 n = outward(faces_[f]);
    const bool back = n.dot(Vec3{faces_[f].normal[0], faces_[f].normal[1], faces_[f].normal[2]}) < 0;
    const std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    for (auto c : of) {
      const Point& p = points_[c];
      m.positions.insert(m.positions.end(), {float(p.x - m.origin.x), float(p.y - m.origin.y), float(p.z - m.origin.z)});
      m.normals.insert(m.normals.end(), {float(n.x), float(n.y), float(n.z)});
    }
    for (auto& k : tris) {
      m.indices.insert(m.indices.end(), {base + std::uint32_t(k[0]), base + std::uint32_t(k[back ? 2 : 1]), base + std::uint32_t(k[back ? 1 : 2])});
      m.triangleFace.push_back(std::uint32_t(f + 1));
    }
  }
}

TopoDS_Shape Solid::meshed() const {
  const TopoDS_Shape s = shape();
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s, TopAbs_FACE, faces);
  std::vector<std::uint32_t> of;
  std::vector<std::array<int, 3>> tris;
  const BRep_Builder build;
  for (std::size_t f = 0; f < faces_.size(); ++f) {
    if (!pieces(f, of, tris)) return {};
    if (of.empty()) continue;
    const TopoDS_Face face = TopoDS::Face(faces(int(f) + 1));
    const gp_Pln plane = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face))->Pln();
    Handle(Poly_Triangulation) t = new Poly_Triangulation(int(of.size()), int(tris.size()), true);
    for (std::size_t i = 0; i < of.size(); ++i) {
      const gp_Pnt p(points_[of[i]].x, points_[of[i]].y, points_[of[i]].z);
      double u = 0, v = 0;
      ElSLib::Parameters(plane, p, u, v);
      t->SetNode(int(i) + 1, p), t->SetUVNode(int(i) + 1, gp_Pnt2d(u, v));
    }
    // Round the surface's own way, whichever side of it is out: a left handed plane's runs against `normal`.
    const bool back = faces_[f].left;
    for (std::size_t i = 0; i < tris.size(); ++i) t->SetTriangle(int(i) + 1, Poly_Triangle(tris[i][0] + 1, tris[i][back ? 2 : 1] + 1, tris[i][back ? 1 : 2] + 1));
    build.UpdateFace(face, t);
  }
  return s;
}

DisplayMesh Solid::mesh() const {
  DisplayMesh m;
  m.box = box();
  m.origin = m.box.center();
  addFaces(m);
  if (m.indices.empty()) return m;
  // What each edge is to its faces, as kindsOf() in tessellate.cpp has it.
  struct Around {
    int uses = 0;
    std::uint32_t a = 0, b = 0;
  };
  std::vector<Around> around(edges_.size());
  for (std::size_t f = 0; f < faces_.size(); ++f) {
    const std::size_t end = f + 1 < faces_.size() ? faces_[f + 1].wires : wires_.size();
    for (std::size_t u = wires_[faces_[f].wires].edges; u < (end < wires_.size() ? wires_[end].edges : uses_.size()); ++u) {
      Around& e = around[uses_[u] / 2];
      (e.uses == 0 ? e.a : e.b) = std::uint32_t(f);
      ++e.uses;
    }
  }
  auto towards = [&](std::uint32_t f) { return Vec3{faces_[f].normal[0], faces_[f].normal[1], faces_[f].normal[2]} * (faces_[f].left != faces_[f].turned ? -1.0 : 1.0); };
  static const double kSmooth = std::cos(2 * 3.14159265358979323846 / 180);
  for (std::size_t i = 0; i < edges_.size(); ++i) {
    const Around& e = around[i];
    m.edgeKind.push_back(e.uses == 0 ? LineKind::Curve : e.uses == 1 ? LineKind::Naked : e.uses > 2 ? LineKind::NonManifold : e.a == e.b ? LineKind::Seam :
                         towards(e.a).dot(towards(e.b)) >= kSmooth ? LineKind::Smooth : LineKind::Sharp);
    const Point &p = points_[edges_[i].a], &q = points_[edges_[i].b];
    for (const Point* k : {&p, &q}) m.edgePoints.insert(m.edgePoints.end(), {float(k->x - m.origin.x), float(k->y - m.origin.y), float(k->z - m.origin.z)});
    m.segmentEdge.push_back(std::uint32_t(i + 1));
    m.edgePolylines.push_back({{p.x, p.y, p.z}, {q.x, q.y, q.z}});
    m.edgeMidpoints.push_back({(p.x + q.x) / 2, (p.y + q.y) / 2, (p.z + q.z) / 2});
  }
  // In the order in which the exact solid has them.
  std::vector<bool> seen(points_.size());
  for (std::uint32_t u : uses_) {
    const Edge& e = edges_[u / 2];
    for (std::uint32_t c : {e.turned ? e.b : e.a, e.turned ? e.a : e.b})
      if (!seen[c]) seen[c] = true, m.vertices.push_back({points_[c].x, points_[c].y, points_[c].z});
  }
  return m;
}

}  // namespace ak::flat
