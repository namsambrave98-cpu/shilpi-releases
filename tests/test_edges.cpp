// What each edge line of an object is, and the finer meshes of Rendered views.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopoDS_Face.hxx>

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

using namespace ak;

namespace {
TopoDS_Shape made(const std::string& line) {
  static Document d;
  const auto ids = CommandSession::runLine(d, line);
  REQUIRE_MESSAGE(!ids.empty(), line);
  return d.get(ids.back())->shape;
}
std::map<LineKind, int> kinds(const DisplayMesh& m) {
  std::map<LineKind, int> n;
  for (auto k : m.edgeKind) ++n[k];
  return n;
}
DisplayMesh fineOf(const TopoDS_Shape& s, double off = 0.05) {
  TessellationOptions t;
  t.fine = true, t.linearDeflection = off;
  return tessellate(s, t);
}
}  // namespace

TEST_CASE("Every edge knows what it is to the faces round it") {
  for (const bool fine : {false, true}) {
    CAPTURE(fine);
    auto of = [&](const TopoDS_Shape& s) { return kinds(fine ? fineOf(s) : tessellate(s)); };
    auto box = of(made("Box 0,0,0 10,10 10"));
    CHECK(box[LineKind::Sharp] == 12);
    CHECK(box.size() == 1);
    auto cyl = of(made("Cylinder 0,0,0 10 20"));
    CHECK(cyl[LineKind::Sharp] == 2);
    CHECK(cyl[LineKind::Seam] == 1);
    CHECK(cyl[LineKind::Naked] == 0);
    auto sheet = of(made("Plane 0,0,0 10,10"));
    CHECK(sheet[LineKind::Naked] == 4);
    CHECK(sheet.size() == 1);
    auto curve = of(made("Circle 0,0,0 10"));
    CHECK(curve[LineKind::Curve] == 1);
  }
}

TEST_CASE("Edges where faces run on into each other are smooth") {
  Document d;
  const auto id = CommandSession::runLine(d, "Box 0,0,0 40,40 40")[0];
  CommandSession::runLine(d, "FilletEdge #" + std::to_string(id) + ".e1 enter 5");
  const TopoDS_Shape shape = d.get(d.objectIds().back())->shape;
  auto n = kinds(tessellate(shape));
  CHECK(n[LineKind::Smooth] == 2);
  CHECK(n[LineKind::Naked] == 0);

  // In a fine mesh the two sides of such an edge have the same normals, so that no line shows.
  const auto m = fineOf(shape);
  std::map<std::tuple<long, long, long>, std::vector<Vec3>> at;
  const std::size_t count = m.positions.size() / 3;
  for (std::size_t i = 0; i < count; ++i)
    at[{std::lround(m.positions[3 * i] * 1000), std::lround(m.positions[3 * i + 1] * 1000), std::lround(m.positions[3 * i + 2] * 1000)}].push_back(
        {m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]});
  int shared = 0;
  for (auto& [p, all] : at) {
    bool same = false;
    for (std::size_t i = 0; i < all.size(); ++i)
      for (std::size_t j = 0; j < i; ++j) {
        const double c = all[i].dot(all[j]);
        CHECK((c > 0.99999 || c < 0.8));   // the same, or a real corner
        same = same || c > 0.99999;
      }
    shared += same;
  }
  CHECK(shared >= 4);
}

TEST_CASE("Fine meshes have the surface's own normals and lie closer to it") {
  const auto ball = made("Sphere 0,0,0 100");
  CHECK(isRound(ball));
  CHECK(!isRound(made("Box 0,0,0 10,10 10")));
  const auto usual = tessellate(ball), fine = fineOf(ball, 0.02);
  CHECK(fine.triangleCount() > usual.triangleCount() * 4);
  double worst = 0;
  for (std::size_t i = 0; i < fine.positions.size() / 3; ++i) {
    const Vec3 p{fine.positions[3 * i], fine.positions[3 * i + 1], fine.positions[3 * i + 2]}, n{fine.normals[3 * i], fine.normals[3 * i + 1], fine.normals[3 * i + 2]};
    worst = std::max(worst, 1 - p.normalized().dot(n));
  }
  CHECK(worst < 1e-5);
}

TEST_CASE("Polygon meshes are shaded smoothly in fine meshes, but for their sharp edges") {
  Document d;
  const auto ball = CommandSession::runLine(d, "MeshSphere 0,0,0 50")[0], box = CommandSession::runLine(d, "MeshBox 100,0,0 150,50 50")[0];
  const auto m = fineOf(d.get(ball)->shape);
  double worst = 0;
  for (std::size_t i = 0; i < m.positions.size() / 3; ++i) {
    const Vec3 p{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]}, n{m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]};
    worst = std::max(worst, 1 - p.normalized().dot(n));
  }
  CHECK(worst < 0.02);
  auto k = kinds(m);
  CHECK(k[LineKind::Naked] == 0);
  CHECK(k[LineKind::Wire] > 100);
  const auto b = fineOf(d.get(box)->shape);
  for (std::size_t i = 0; i < b.normals.size() / 3; ++i) {   // straight out of its sides
    const double x = std::abs(b.normals[3 * i]), y = std::abs(b.normals[3 * i + 1]), z = std::abs(b.normals[3 * i + 2]);
    CHECK(std::max({x, y, z}) > 0.9999);
  }
  auto q = kinds(b);
  CHECK(q[LineKind::Sharp] >= 12);
}

namespace {
// A wavy bicubic sheet, its faces sharing edges: `n` by `n` of them.
TopoDS_Shape wavySheet(int n, Handle(Geom_BSplineSurface)& surface, double high = 60) {
  constexpr int kPoles = 7;
  TColgp_Array2OfPnt pole(1, kPoles, 1, kPoles);
  for (int i = 1; i <= kPoles; ++i)
    for (int j = 1; j <= kPoles; ++j) pole(i, j) = gp_Pnt(100 * i, 100 * j, high * std::sin(i * 1.3) * std::cos(j * 0.9));
  TColStd_Array1OfReal knot(1, kPoles - 2);
  TColStd_Array1OfInteger times(1, kPoles - 2);
  for (int i = 1; i <= kPoles - 2; ++i) knot(i) = (i - 1.0) / (kPoles - 3), times(i) = i == 1 || i == kPoles - 2 ? 4 : 1;
  surface = new Geom_BSplineSurface(pole, knot, knot, times, times, 3, 3);
  BRepBuilderAPI_Sewing sewing(1e-6);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) sewing.Add(BRepBuilderAPI_MakeFace(surface, double(i) / n, double(i + 1) / n, double(j) / n, double(j + 1) / n, 1e-7).Face());
  sewing.Perform();
  return sewing.SewedShape();
}
Vec3 at(const std::vector<float>& v, std::size_t i) { return {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]}; }
}  // namespace

TEST_CASE("Curved faces are shaded by their surfaces, the same on both sides of a smooth edge") {
  Handle(Geom_BSplineSurface) surface;
  const TopoDS_Shape sheet = wavySheet(2, surface);
  auto check = [&](const DisplayMesh& m) {
    std::map<std::array<int, 3>, Vec3> seen;
    int shared = 0;
    double worst = 0, apart = 0;
    for (std::size_t i = 0; i * 3 < m.positions.size(); ++i) {
      const Vec3 p = at(m.positions, i), n = at(m.normals, i), w = m.origin + p;
      GeomAPI_ProjectPointOnSurf foot(gp_Pnt(w.x, w.y, w.z), surface);
      REQUIRE(foot.NbPoints() > 0);
      double u, v;
      foot.LowerDistanceParameters(u, v);
      gp_Pnt q;
      gp_Vec du, dv;
      surface->D1(u, v, q, du, dv);
      gp_Vec s = du.Crossed(dv).Normalized();
      worst = std::max(worst, std::acos(std::min(1.0, std::abs(s.X() * n.x + s.Y() * n.y + s.Z() * n.z))));
      const std::array<int, 3> key{int(std::lround(w.x * 100)), int(std::lround(w.y * 100)), int(std::lround(w.z * 100))};
      if (const auto [it, fresh] = seen.try_emplace(key, n); !fresh) ++shared, apart = std::max(apart, (it->second - n).length());
    }
    CHECK(shared > 4);
    CHECK(apart < 1e-6);
    CHECK(worst < 3.14159265358979 / 180);
  };
  DisplayMesh m = tessellate(sheet);
  check(m);
  const std::vector<float> before = m.normals;
  m.dropFaces();
  addFaces(m, sheet);
  check(m);
  CHECK(m.normals == before);
}

TEST_CASE("A box keeps its sharp corners, and simple shapes their triangles") {
  const TopoDS_Shape box = made("Box 0,0,0 10,10 10");
  DisplayMesh m = tessellate(box);
  CHECK(m.triangleCount() == 12);
  auto square = [&](const DisplayMesh& d) {
    for (std::size_t i = 0; i * 3 < d.normals.size(); ++i) {
      const Vec3 n = at(d.normals, i);
      CHECK(std::max({std::abs(n.x), std::abs(n.y), std::abs(n.z)}) == doctest::Approx(1));
    }
  };
  square(m);
  m.dropFaces();
  addFaces(m, box);
  CHECK(m.triangleCount() == 12);
  square(m);
}

TEST_CASE("A shape of very many free-form faces turns less from triangle to triangle") {
  // How far the light turns across a triangle (degrees): the most that all but `share` of them turn.
  auto turn = [&](const DisplayMesh& m, double share) {
    std::vector<double> all;
    for (std::size_t t = 0; t < m.triangleCount(); ++t) {
      double worst = 0;
      for (int k = 0; k < 3; ++k)
        worst = std::max(worst, std::acos(std::min(1.0, at(m.normals, m.indices[t * 3 + std::size_t(k)]).dot(at(m.normals, m.indices[t * 3 + std::size_t((k + 1) % 3)])))));
      all.push_back(worst * 180 / 3.14159265358979);
    }
    std::sort(all.begin(), all.end());
    return all[std::min(all.size() - 1, std::size_t(double(all.size()) * (1 - share)))];
  };
  Handle(Geom_BSplineSurface) surface;
  const TopoDS_Shape many = wavySheet(15, surface, 900), few = wavySheet(14, surface, 900);   // 225 faces and 196
  const double finer = turn(tessellate(many), 0.01), usual = turn(tessellate(few), 0.01);
  CHECK(usual > 40);              // as before
  CHECK(finer < 0.7 * usual);
  CHECK(turn(tessellate(wavySheet(15, surface, 900), displayQuality("Jagged")), 0.01) > 40);   // not where a quality was chosen
  // No corner is lit from the side: beside an edge there are slivers, whose own normals say nothing.
  CHECK(turn(tessellate(wavySheet(15, surface)), 0) < 25);
}

TEST_CASE("A file from before the finer triangles is drawn like a new import") {
  Handle(Geom_BSplineSurface) surface;
  const TopoDS_Shape sheet = wavySheet(15, surface, 900);
  const std::size_t fresh = tessellate(wavySheet(15, surface, 900)).triangleCount();
  // as 0.7.0 left the triangles in the shape: 15 degrees along the edges and twice that inside
  TessellationOptions rough;
  rough.angularDeflectionDeg = 35;
  meshForDisplay(sheet, rough);
  const std::size_t coarse = tessellate(sheet, rough).triangleCount();
  REQUIRE(coarse < fresh * 3 / 4);
  Document d;
  {
    Object o;
    o.shape = sheet;
    Transaction tx(d, "add");
    d.add(o);
  }
  const std::string saved = io::toAkrString(d);
  auto opened = [](const std::string& text) {
    Document e;
    io::fromAkrString(e, text);
    return tessellate(e.state().objects.begin()->second->shape).triangleCount();
  };
  // a file that says it is new keeps what it holds
  CHECK(opened(saved) < fresh * 3 / 4);
  const std::size_t at = saved.find("\"drawing\"");
  REQUIRE(at != std::string::npos);
  std::string older = saved;
  older.erase(at, saved.find('\n', at) - at);
  CHECK(std::abs(double(opened(older)) - double(fresh)) < 0.01 * double(fresh));   // text and back moves a point or two
  // a quality chosen keeps what is there; Normal chosen by name is the usual one
  for (const char* quality : {"Jagged", "Normal"}) {
    {
      Transaction tx(d, "quality");
      d.setNote("displayquality", quality);
    }
    std::string then = io::toAkrString(d);
    const std::size_t mark = then.find("\"drawing\"");
    then.erase(mark, then.find('\n', mark) - mark);
    CAPTURE(quality);
    CHECK((opened(then) < fresh * 3 / 4) == (std::string(quality) == "Jagged"));
  }
}

namespace {
// Triangle edges that only one triangle has, by where their ends are, and what normals meet at each place.
struct Drawn {
  std::vector<std::array<Vec3, 2>> open;
  double apart = 0;   // degrees: between normals at one place
};
Drawn joined(const DisplayMesh& m) {
  auto point = [&](std::uint32_t i) { return m.origin + Vec3{m.positions[i * 3], m.positions[i * 3 + 1], m.positions[i * 3 + 2]}; };
  auto key = [](const Vec3& p) { return std::array<long long, 3>{std::llround(p.x * 100), std::llround(p.y * 100), std::llround(p.z * 100)}; };
  std::map<std::array<long long, 3>, std::vector<std::uint32_t>> at;
  std::map<std::pair<std::array<long long, 3>, std::array<long long, 3>>, std::pair<int, std::array<Vec3, 2>>> used;
  for (std::size_t t = 0; t < m.indices.size(); t += 3)
    for (int k = 0; k < 3; ++k) {
      const std::uint32_t a = m.indices[t + k], b = m.indices[t + (k + 1) % 3];
      at[key(point(a))].push_back(a);
      auto x = key(point(a)), y = key(point(b));
      if (x == y) continue;
      auto& u = used[x < y ? std::pair{x, y} : std::pair{y, x}];
      ++u.first, u.second = {point(a), point(b)};
    }
  Drawn d;
  for (auto& [_, u] : used)
    if (u.first == 1) d.open.push_back(u.second);
  for (auto& [_, corners] : at)
    for (std::uint32_t i : corners) {
      const float *a = &m.normals[i * 3], *b = &m.normals[corners.front() * 3];
      d.apart = std::max(d.apart, std::acos(std::clamp(double(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]), -1.0, 1.0)) * 180 / 3.14159265358979323846);
    }
  return d;
}
}  // namespace

TEST_CASE("Patches of four sides are drawn as grids that meet without cracks") {
  Handle(Geom_BSplineSurface) surface;
  const TopoDS_Shape sheet = wavySheet(15, surface, 900);
  const DisplayMesh m = tessellate(sheet);
  // rows and columns straight across: few different values each way inside a patch
  int looked = 0;
  for (TopExp_Explorer x(sheet, TopAbs_FACE); x.More() && looked < 20; x.Next(), ++looked) {
    TopLoc_Location loc;
    const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(TopoDS::Face(x.Current()), loc);
    REQUIRE(!t.IsNull());
    std::set<long long> u, v;
    for (int i = 1; i <= t->NbNodes(); ++i) u.insert(std::llround(t->UVNode(i).X() * 1e6)), v.insert(std::llround(t->UVNode(i).Y() * 1e6));
    CHECK(u.size() <= 33);   // its own divisions and those of a finer neighbour on two sides
    CHECK(v.size() <= 33);
  }
  // open only round the outside, where the sheet ends
  const BBox box = m.box;
  auto outside = [&](const Vec3& p) {
    return std::fabs(p.x - box.min.x) < 0.5 || std::fabs(p.x - box.max.x) < 0.5 || std::fabs(p.y - box.min.y) < 0.5 || std::fabs(p.y - box.max.y) < 0.5;
  };
  const Drawn d = joined(m);
  REQUIRE(!d.open.empty());
  for (auto& e : d.open) CHECK((outside(e[0]) && outside(e[1])));
  CHECK(d.apart < 1);
  // the same where the object is placed elsewhere
  gp_Trsf away;
  away.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 0.5);
  away.SetTranslationPart(gp_Vec(5000, -200, 30));
  Handle(Geom_BSplineSurface) again;
  const DisplayMesh there = tessellate(wavySheet(15, again, 900).Moved(TopLoc_Location(away)));
  CHECK(there.triangleCount() == m.triangleCount());
  CHECK(joined(there).open.size() == d.open.size());
}

TEST_CASE("A grid is fine enough where a patch turns sharply in one part of it") {
  // 225 patches of ten cells; every other column has a ridge running near one side of its patches, high at some rows
  // and gone at others, so that patches with many steps and with few share sides
  constexpr int kAcross = 15, kPoles = 13;
  constexpr double kWide = 50;
  TColStd_Array1OfReal knot(1, kPoles - 2);
  TColStd_Array1OfInteger times(1, kPoles - 2);
  for (int i = 1; i <= kPoles - 2; ++i) knot(i) = (i - 1.0) / (kPoles - 3), times(i) = i == 1 || i == kPoles - 2 ? 4 : 1;
  double where[kPoles];  // the place along a side that each pole speaks for
  for (int i = 0; i < kPoles; ++i) {
    auto at = [](int k) { return std::clamp(k - 3, 0, kPoles - 3) / double(kPoles - 3); };
    where[i] = (at(i + 1) + at(i + 2) + at(i + 3)) / 3;
  }
  std::vector<Handle(Geom_BSplineSurface)> surfaces;
  BRepBuilderAPI_Sewing sewing(1e-6);
  for (int a = 0; a < kAcross; ++a)
    for (int b = 0; b < kAcross; ++b) {
      TColgp_Array2OfPnt pole(1, kPoles, 1, kPoles);
      for (int i = 0; i < kPoles; ++i)
        for (int j = 0; j < kPoles; ++j) {
          const double x = (where[i] - .75) / .07;
          auto high = [](int row) { return row % 4 < 2 ? 4.0 : 0.0; };
          const double z = i > 0 && i < kPoles - 1 && a % 2 == 0 ? (high(b) + (high(b + 1) - high(b)) * where[j]) * std::exp(-x * x) : 0;
          pole(i + 1, j + 1) = gp_Pnt(kWide * (a + where[i]), kWide * (b + where[j]), z);
        }
      surfaces.push_back(new Geom_BSplineSurface(pole, knot, knot, times, times, 3, 3));
      sewing.Add(BRepBuilderAPI_MakeFace(surfaces.back(), 1e-7).Face());
    }
  sewing.Perform();
  const TopoDS_Shape sheet = sewing.SewedShape();
  const DisplayMesh m = tessellate(sheet);
  // the normals blended across each triangle, as the light is, against the surface's own there
  double worst = 0;
  int faces = 0;
  for (TopExp_Explorer x(sheet, TopAbs_FACE); x.More(); x.Next(), ++faces) {
    TopLoc_Location loc;
    const TopoDS_Face face = TopoDS::Face(x.Current());
    const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(face, loc);
    REQUIRE(!t.IsNull());
    const Handle(Geom_Surface) s = BRep_Tool::Surface(face);
    auto normal = [&](const gp_Pnt2d& at) {
      gp_Pnt q;
      gp_Vec du, dv;
      s->D1(at.X(), at.Y(), q, du, dv);
      return du.Crossed(dv).Normalized();
    };
    for (int k = 1; k <= t->NbTriangles(); ++k) {
      int n[3];
      t->Triangle(k).Get(n[0], n[1], n[2]);
      const gp_Pnt2d uv[3] = {t->UVNode(n[0]), t->UVNode(n[1]), t->UVNode(n[2])};
      const gp_Vec corner[3] = {normal(uv[0]), normal(uv[1]), normal(uv[2])};
      for (int i = 0; i <= 4; ++i)
        for (int j = 0; i + j <= 4; ++j) {
          const double B[3] = {i / 4.0, j / 4.0, (4 - i - j) / 4.0};
          const gp_Vec blend = corner[0] * B[0] + corner[1] * B[1] + corner[2] * B[2];
          const gp_Pnt2d at(uv[0].X() * B[0] + uv[1].X() * B[1] + uv[2].X() * B[2], uv[0].Y() * B[0] + uv[1].Y() * B[1] + uv[2].Y() * B[2]);
          worst = std::max(worst, blend.Angle(normal(at)) * 180 / 3.14159265358979323846);
        }
    }
  }
  REQUIRE(faces == kAcross * kAcross);
  MESSAGE("blended light misses the surface's by " << worst << " degrees at most, with " << m.triangleCount() << " triangles");
  CHECK(worst < 1.5);
  CHECK(m.triangleCount() < 225 * 900);
  // neighbours meet in the same points, whatever their steps
  const BBox box = m.box;
  auto outside = [&](const Vec3& p) {
    return std::fabs(p.x - box.min.x) < 0.5 || std::fabs(p.x - box.max.x) < 0.5 || std::fabs(p.y - box.min.y) < 0.5 || std::fabs(p.y - box.max.y) < 0.5;
  };
  const Drawn d = joined(m);
  REQUIRE(!d.open.empty());
  for (auto& e : d.open) CHECK((outside(e[0]) && outside(e[1])));
}

TEST_CASE("A trimmed patch among grids goes to the mesher and still meets them") {
  Handle(Geom_BSplineSurface) surface;
  const TopoDS_Shape sheet = wavySheet(15, surface, 900);
  const gp_Ax2 through(gp_Pnt(350, 350, -2000), gp_Dir(0, 0, 1));
  const TopoDS_Shape holed = BRepAlgoAPI_Cut(sheet, BRepPrimAPI_MakeCylinder(through, 55, 4000).Shape()).Shape();
  tessellate(sheet);   // the patches left whole keep the grids they have
  const DisplayMesh m = tessellate(holed);
  const BBox box = m.box;
  int rim = 0;
  for (auto& e : joined(m).open) {
    const Vec3 p = e[0];
    const bool outside = std::fabs(p.x - box.min.x) < 0.5 || std::fabs(p.x - box.max.x) < 0.5 || std::fabs(p.y - box.min.y) < 0.5 || std::fabs(p.y - box.max.y) < 0.5;
    const bool hole = std::fabs(std::hypot(p.x - 350, p.y - 350) - 55) < 0.5;
    CHECK((outside || hole));
    rim += hole;
  }
  CHECK(rim > 12);
}
