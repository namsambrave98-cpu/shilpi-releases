// Solids of flat faces kept as numbers: the exact solid comes back with every face, edge and corner in its place, the
// picture on the screen is the same, and the model never notices.
#include <akriti/commands.hpp>
#include <akriti/flat.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mapping.hpp>
#include <akriti/shape.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeWedge.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Plane.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Trsf.hxx>

#include <doctest.h>

#include "test_tmp.hpp"

#include <array>
#include <cmath>
#include <map>
#include <random>
#include <sstream>

using namespace ak;

namespace {

TopoDS_Shape boxAt(double x, double y, double z, double a, double b, double c) { return BRepPrimAPI_MakeBox(gp_Pnt(x, y, z), gp_Pnt(x + a, y + b, z + c)).Shape(); }
TopoDS_Shape solidOf(const TopoDS_Shape& s) { return TopExp_Explorer(s, TopAbs_SOLID).Current(); }
TopoDS_Shape wall() {
  TopoDS_Shape s = boxAt(0, 0, 0, 6000, 200, 3000);
  for (int i = 0; i < 3; ++i) s = BRepAlgoAPI_Cut(s, boxAt(500 + 1900 * i, -10, i == 1 ? -10 : 900, 1000, 400, 1200)).Shape();
  return solidOf(s);
}

// Every face, edge and corner, by its number, is what it was.
void same(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  for (const auto kind : {TopAbs_SHELL, TopAbs_FACE, TopAbs_WIRE, TopAbs_EDGE, TopAbs_VERTEX}) {
    TopTools_IndexedMapOfShape x, y;
    TopExp::MapShapes(a, kind, x), TopExp::MapShapes(b, kind, y);
    REQUIRE(x.Extent() == y.Extent());
    for (int i = 1; i <= x.Extent(); ++i) {
      const TopoDS_Shape &p = x(i), &q = y(i);
      CHECK(p.Orientation() == q.Orientation());
      CHECK(p.Closed() == q.Closed());
      if (kind == TopAbs_VERTEX) {
        CHECK(BRep_Tool::Pnt(TopoDS::Vertex(p)).Distance(BRep_Tool::Pnt(TopoDS::Vertex(q))) == 0);
        CHECK(BRep_Tool::Tolerance(TopoDS::Vertex(p)) == doctest::Approx(BRep_Tool::Tolerance(TopoDS::Vertex(q))));
      } else if (kind == TopAbs_EDGE) {
        double f, l, g, m;
        const auto c = BRep_Tool::Curve(TopoDS::Edge(p), f, l), d = BRep_Tool::Curve(TopoDS::Edge(q), g, m);
        CHECK(f == doctest::Approx(g));
        CHECK(l == doctest::Approx(m));
        for (double t : {f, (f + l) / 2, l}) CHECK(c->Value(t).Distance(d->Value(t)) < 1e-6);
        const auto faces = [](const TopoDS_Shape& of, int k) {
          TopTools_IndexedDataMapOfShapeListOfShape m;
          TopExp::MapShapesAndAncestors(of, TopAbs_EDGE, TopAbs_FACE, m);
          const auto& l = m(k);
          return l.Extent() == 2 && BRep_Tool::HasContinuity(TopoDS::Edge(m.FindKey(k)), TopoDS::Face(l.First()), TopoDS::Face(l.Last()));
        };
        CHECK(faces(a, i) == faces(b, i));
        CHECK(TopExp::FirstVertex(TopoDS::Edge(p)).Orientation() == TopExp::FirstVertex(TopoDS::Edge(q)).Orientation());
      } else if (kind == TopAbs_FACE) {
        const auto s = BRep_Tool::Surface(TopoDS::Face(p)), t = BRep_Tool::Surface(TopoDS::Face(q));
        for (double u : {0.0, 10.0})
          for (double v : {0.0, 7.0}) CHECK(s->Value(u, v).Distance(t->Value(u, v)) < 1e-6);
      }
    }
  }
  CHECK(geom::volume(b) == doctest::Approx(geom::volume(a)).epsilon(1e-9));
  CHECK(BRepCheck_Analyzer(b).IsValid());
}

std::vector<double> areas(const DisplayMesh& m, std::vector<Vec3>* normals = nullptr) {
  std::vector<double> out;
  for (std::size_t t = 0; t < m.triangleCount(); ++t) {
    const std::size_t f = m.triangleFace[t];
    if (out.size() < f) out.resize(f), normals ? normals->resize(f) : void();
    Vec3 p[3];
    for (int k = 0; k < 3; ++k)
      for (int d = 0; d < 3; ++d) (&p[k].x)[d] = m.positions[m.indices[t * 3 + std::size_t(k)] * 3 + std::size_t(d)];
    const Vec3 n = (p[1] - p[0]).cross(p[2] - p[0]);
    out[f - 1] += n.length() / 2;
    const std::size_t c = m.indices[t * 3] * 3;
    CHECK(n.normalized().dot(Vec3{m.normals[c], m.normals[c + 1], m.normals[c + 2]}) > 0.999);  // the triangles look where they say
    if (normals) (*normals)[f - 1] = n.normalized();
  }
  return out;
}

// The picture is the same as of the exact solid.
void looksSame(const DisplayMesh& a, const DisplayMesh& b) {
  std::vector<Vec3> na, nb;
  const auto fa = areas(a, &na), fb = areas(b, &nb);
  REQUIRE(fa.size() == fb.size());
  for (std::size_t i = 0; i < fa.size(); ++i) {
    CHECK(fb[i] == doctest::Approx(fa[i]).epsilon(1e-3));
    CHECK(na[i].dot(nb[i]) > 0.999);
  }
  CHECK(a.edgeKind == b.edgeKind);
  CHECK(a.segmentEdge == b.segmentEdge);
  REQUIRE(a.edgePolylines.size() == b.edgePolylines.size());
  for (std::size_t i = 0; i < a.edgePolylines.size(); ++i) {
    REQUIRE(a.edgePolylines[i].size() == b.edgePolylines[i].size());
    for (std::size_t k = 0; k < a.edgePolylines[i].size(); ++k) CHECK((a.edgePolylines[i][k] - b.edgePolylines[i][k]).length() < 1e-6);
  }
  auto points = [](const std::vector<Vec3>& p, const std::vector<Vec3>& q) {
    REQUIRE(p.size() == q.size());
    for (std::size_t i = 0; i < p.size(); ++i) CHECK((p[i] - q[i]).length() < 1e-6);
  };
  points(a.vertices, b.vertices), points(a.edgeMidpoints, b.edgeMidpoints);
  CHECK((a.box.min - b.box.min).length() < 1e-5);
  CHECK((a.box.max - b.box.max).length() < 1e-5);
}

void check(const TopoDS_Shape& s) {
  CAPTURE(s.ShapeType());
  CAPTURE(geom::describe(s));
  const auto n = flat::Solid::of(s);
  REQUIRE(n);
  same(s, n->shape());
  const DisplayMesh exact = tessellate(n->shape()), light = n->mesh();
  REQUIRE_FALSE(light.indices.empty());
  looksSame(exact, light);
  CHECK(n->volume() == doctest::Approx(geom::volume(s)).epsilon(1e-9));
  CHECK(n->area() == doctest::Approx(geom::area(s)).epsilon(1e-9));
  CHECK(flat::Solid::of(n->shape()));  // and once more
}

}  // namespace

TEST_CASE("flat solids come back from their numbers as they were") {
  check(boxAt(1, 2, 3, 100, 50, 20));
  check(wall());
  check(BRepPrimAPI_MakeWedge(100, 60, 80, 30).Shape());
  // A slab with a courtyard, drawn clockwise and pushed down.
  BRepBuilderAPI_MakePolygon out, in;
  for (const gp_Pnt& p : {gp_Pnt(0, 0, 0), gp_Pnt(0, 900, 0), gp_Pnt(400, 900, 0), gp_Pnt(400, 500, 0), gp_Pnt(1000, 500, 0), gp_Pnt(1000, 0, 0)}) out.Add(p);
  for (const gp_Pnt& p : {gp_Pnt(100, 100, 0), gp_Pnt(300, 100, 0), gp_Pnt(200, 300, 0)}) in.Add(p);
  out.Close(), in.Close();
  BRepBuilderAPI_MakeFace face(out.Wire());
  face.Add(in.Wire());
  check(BRepPrimAPI_MakePrism(face.Face(), gp_Vec(0, 0, -150)).Shape());
  // Mirrored: its planes are left handed.
  gp_Trsf mirror;
  mirror.SetMirror(gp_Ax2(gp_Pnt(5, 0, 0), gp_Dir(1, 0.3, 0)));
  check(BRepBuilderAPI_Transform(wall(), mirror, true).Shape());
  gp_Trsf turn;
  turn.SetRotation(gp_Ax1(gp_Pnt(3, 4, 5), gp_Dir(1, 2, 3)), 0.7);
  check(BRepBuilderAPI_Transform(wall(), turn, true).Shape());
}

TEST_CASE("solids cut at random come back too") {
  std::mt19937 r(11);
  auto real = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(r); };
  int light = 0;
  for (int i = 0; i < 40; ++i) {
    TopoDS_Shape s = boxAt(real(-50, 50), real(-50, 50), 0, real(50, 300), real(50, 300), real(50, 300));
    for (int k = 0; k < 4; ++k) {
      gp_Trsf t;
      t.SetRotation(gp_Ax1(gp_Pnt(real(0, 200), real(0, 200), real(0, 200)), gp_Dir(real(-1, 1), real(-1, 1), real(0.1, 1))), k % 2 ? real(0, 3) : 0);
      const TopoDS_Shape tool = BRepBuilderAPI_Transform(boxAt(real(-20, 150), real(-20, 150), real(-20, 150), real(20, 120), real(20, 120), real(20, 400)), t, true).Shape();
      const TopoDS_Shape next = k == 3 ? BRepAlgoAPI_Common(s, tool).Shape() : BRepAlgoAPI_Cut(s, tool).Shape();
      if (TopExp_Explorer(next, TopAbs_SOLID).More()) s = solidOf(next);
    }
    if (!flat::Solid::of(s)) continue;
    ++light;
    check(s);
  }
  CHECK(light >= 30);
}

TEST_CASE("what is not flat, or holds more than the numbers, stays exact") {
  CHECK_FALSE(flat::Solid::of(BRepPrimAPI_MakeCylinder(10, 20).Shape()));
  CHECK_FALSE(flat::Solid::of(TopoDS_Shape()));
  CHECK_FALSE(flat::Solid::of(BRepAlgoAPI_Cut(boxAt(0, 0, 0, 50, 50, 50), BRepPrimAPI_MakeCylinder(10, 80).Shape()).Shape()));
  const TopoDS_Shape box = boxAt(0, 0, 0, 50, 50, 50);
  CHECK_FALSE(flat::Solid::of(TopExp_Explorer(box, TopAbs_FACE).Current()));
  BRepFilletAPI_MakeFillet f(box);
  f.Add(5, TopoDS::Edge(TopExp_Explorer(box, TopAbs_EDGE).Current()));
  CHECK_FALSE(flat::Solid::of(f.Shape()));
}

TEST_CASE("a light shape stands in for the exact one") {
  const TopoDS_Shape w = wall();
  gp_Trsf t;
  t.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 0.4);
  t.SetTranslationPart(gp_Vec(1000, 2000, 3000));
  for (const TopoDS_Shape& s : {w, TopoDS_Shape(w.Moved(TopLoc_Location(t))), TopoDS_Shape(w.Reversed())}) {
    Shape light = s;
    REQUIRE(light.settle());
    CHECK(light.settle());
    REQUIRE(light.flat());
    CHECK(light.ShapeType() == TopAbs_SOLID);
    CHECK(light.Orientation() == s.Orientation());
    CHECK((light.Location() == s.Location()));
    CHECK(light.bytes() < 5000);   // the exact one takes 60 KB, and 34 more with its triangles
    looksSame(tessellate(s), tessellate(light));
    // Made once, and the same for all copies.
    const Shape copy = light;
    CHECK(copy.IsEqual(light));
    CHECK(copy.get().IsEqual(light.get()));
    same(s, light);
    Shape changed = light;
    changed.edit().Reverse();
    CHECK_FALSE(changed.flat());
    CHECK(light.Orientation() == s.Orientation());
  }
  Shape round = BRepPrimAPI_MakeCylinder(10, 20).Shape();
  CHECK_FALSE(round.settle());
  CHECK_FALSE(round.flat());
  CHECK(round.ShapeType() == TopAbs_SOLID);
}

TEST_CASE("textures lie on a light shape as on the exact one") {
  gp_Trsf turn;
  turn.SetRotation(gp_Ax1(gp_Pnt(3, 4, 5), gp_Dir(1, 2, 3)), 0.7);
  const TopoDS_Shape w = wall();
  TextureMapping box;
  box.type = MappingType::Box;
  for (const TopoDS_Shape& s : {w, TopoDS_Shape(w.Reversed()), TopoDS_Shape(w.Moved(TopLoc_Location(turn)))}) {
    Shape light = s;
    REQUIRE(light.settle(true));
    const DisplayMesh a = tessellate(s), b = tessellate(light);
    const auto ua = mapping::surfaceCoordinates(s, a), ub = mapping::surfaceCoordinates(light, b);
    REQUIRE(ub.uv.size() == b.positions.size() / 3 * 2);
    // By face and place, since the corners need not come in the same order.
    std::map<std::array<long, 4>, std::array<float, 4>> at;
    auto each = [](const DisplayMesh& m, auto&& f) {
      for (std::size_t i = 0; i < m.indices.size(); ++i) {
        const std::size_t v = m.indices[i];
        f(std::array<long, 4>{long(m.triangleFace[i / 3]), std::lround(m.origin.x + m.positions[v * 3]), std::lround(m.origin.y + m.positions[v * 3 + 1]), std::lround(m.origin.z + m.positions[v * 3 + 2])}, v);
      }
    };
    each(a, [&](const auto& k, std::size_t v) { at[k] = {ua.uv[v * 2], ua.uv[v * 2 + 1], ua.mm[v * 2], ua.mm[v * 2 + 1]}; });
    int found = 0;
    each(b, [&](const auto& k, std::size_t v) {
      const auto it = at.find(k);
      if (it == at.end()) return;
      ++found;
      CHECK(ub.uv[v * 2] == doctest::Approx(it->second[0]).epsilon(1e-4));
      CHECK(ub.uv[v * 2 + 1] == doctest::Approx(it->second[1]).epsilon(1e-4));
      CHECK(ub.mm[v * 2] == doctest::Approx(it->second[2]).epsilon(1e-3));
      CHECK(ub.mm[v * 2 + 1] == doctest::Approx(it->second[3]).epsilon(1e-3));
    });
    CHECK(found == int(b.indices.size()));
    // A layout that was taken from one is found again on the other.
    const auto net = mapping::baked(s, box, a);
    TextureMapping stuck;
    stuck.type = MappingType::Unwrap, stuck.layout = net;
    const auto now = mapping::customCoordinates(light, stuck, b), direct = mapping::coordinates(light, box, b);
    REQUIRE(now.size() == direct.size());
    for (std::size_t i = 0; i < now.size(); ++i) CHECK(now[i] == doctest::Approx(direct[i]).epsilon(1e-3));
  }
}

TEST_CASE("exact solids that nobody uses go again") {
  Shape::rest(0);
  const std::size_t before = Shape::resting();
  Shape a = boxAt(0, 0, 0, 1, 2, 3), b = boxAt(0, 0, 0, 1, 2, 3);
  REQUIRE((a.settle(true) && b.settle(true)));
  CHECK_FALSE(a.fresh().IsNull());
  CHECK(Shape::resting() == before);           // one look leaves nothing behind
  a.get();
  const TopoDS_Shape held = b.get();
  CHECK(Shape::resting() > before);
  {
    const Shape::Reading thread;
    Shape::rest(0);
    CHECK(b.get().IsEqual(held));
    CHECK(a.get().TShape()->GetRefCount() == 1);
  }
  Shape::rest(0);
  CHECK(b.get().IsEqual(held));                // the same one as long as somebody has it
  CHECK(geom::volume(a) == doctest::Approx(6));
}

TEST_CASE("solids that are one in several places share their numbers") {
  const TopoDS_Shape w = wall();
  gp_Trsf t;
  t.SetTranslation(gp_Vec(0, 5000, 0));
  Shape a, b;
  {
    const Shape::Alike together;
    a = w, b = w.Moved(TopLoc_Location(t));
    a.settle(), b.settle();
  }
  CHECK(a.key() == b.key());
  CHECK(a.get().IsPartner(b.get()));                   // and one exact solid, which a STEP file holds once
  Shape::Apart there;
  const Shape p = a.apart(there), q = b.apart(there);
  CHECK(p.get().IsPartner(q.get()));
  CHECK_FALSE(p.get().IsPartner(a.get()));             // another thread's own
  CHECK(geom::boundingBox(a.at(TopLoc_Location(t))).min.y == doctest::Approx(geom::boundingBox(b).min.y));
  CHECK_FALSE(a.IsEqual(b));
  Shape c = w, other = wall();
  c.settle(), other.settle();
  CHECK(a.key() == c.key());                           // the very same solid, as long as it is there
  CHECK(a.key() != other.key());
}

TEST_CASE("the model keeps boxes and walls as numbers, and every command goes on as before") {
  Document d;
  CommandSession::runLine(d, "Box 0,0,0 100 50 20");
  const ObjectId box = d.objectIds().front();
  CHECK(d.get(box)->shape.flat());
  CHECK(d.get(box)->kind() == GeomKind::Solid);
  CHECK(geom::volume(d.get(box)->shape) == doctest::Approx(100000));
  CommandSession::runLine(d, "Wall 0,1000 5000,1000 5000,4000 enter 200 3000");
  CommandSession::runLine(d, "Cylinder 400,0,0 30 80");
  CHECK_FALSE(d.get(d.objectIds().back())->shape.flat());
  int light = 0;
  for (auto& [id, o] : d.state().objects) light += o->shape.flat() != nullptr;
  CHECK(light == 2);
  for (auto& [id, o] : d.state().objects)
    if (o->shape.flat()) check(o->shape.fresh());   // the wall has corners where a plane goes on
  {
    CommandSession s(d, {});
    CommandSession::runLine(d, "Rectangle 0,8000,0 3000 2000");
    const ObjectId outline = d.objectIds().back();
    CommandSession::runLine(d, "ExtrudeCrv #" + std::to_string(outline) + " enter 150");
    CHECK(d.get(d.objectIds().back())->shape.flat());
    check(d.get(d.objectIds().back())->shape.fresh());
  }
  const std::string id = "#" + std::to_string(box);
  CommandSession::runLine(d, "Move " + id + " enter 0,0,0 10,0,0");
  CHECK(d.get(box)->shape.flat());
  CHECK(geom::boundingBox(d.get(box)->shape).min.x == doctest::Approx(10));
  CommandSession::runLine(d, "FilletEdge " + id + ".e1 enter 5");
  CHECK_FALSE(d.get(box)->shape.flat());      // round now
  CHECK(geom::volume(d.get(box)->shape) < 100000);
  CHECK(d.undo());
  CHECK(d.get(box)->shape.flat());
  // A file holds what it always held, and is read as it always was.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  REQUIRE(e.objectCount() == d.objectCount());
  for (auto& [k, o] : d.state().objects) {
    CHECK(bool(e.get(k)->shape.flat()) == bool(o->shape.flat()));
    CHECK(geom::volume(e.get(k)->shape) == doctest::Approx(geom::volume(o->shape)));
  }
}
