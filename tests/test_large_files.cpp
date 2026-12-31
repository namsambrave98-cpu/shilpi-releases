// What keeps large files quick: packed .ish files, STEP written in one go, the search tree of a drawing.
#include <akriti/commands.hpp>
#include <akriti/draft/db.hpp>
#include <akriti/draft/entity.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/tessellate.hpp>

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <TopLoc_Location.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <doctest.h>

#include "test_tmp.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>

using namespace ak;

namespace {
std::string tmp(const std::string& name) { return std::string(AKRITI_TEST_TMP) + "/" + name; }
std::string bytesOf(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
}  // namespace

TEST_CASE("packing: whatever goes in comes out, also what another program packed") {
  std::mt19937 r(3);
  std::string noise(3'000'017, '\0');
  for (auto& c : noise) c = char(r());
  for (const std::string& s : {std::string(), std::string("a"), std::string(5'000'000, 'x'), noise, std::string(1 << 20, 'q')}) {
    const std::string p = io::packText(s);
    CHECK(io::isPacked(p));
    CHECK((io::unpackText(p) == s));
    CHECK(p.size() < s.size() + s.size() / 1000 + 1000);
  }
  CHECK(io::packText(std::string(5'000'000, 'x')).size() < 100'000);
  CHECK(io::unpackText("{\"plain\": 1}") == "{\"plain\": 1}");
  // gzip's own, with a name in it, and two of them in a row.
  const char other[] = "\037\213\010\010\000\000\000\000\002\377\156\157\164\145\163\056\164\170\164\000\053\110\114\316\116\115\121\110\252\124\110\314\313\057\311\110\055\122\050\050\312\117\057\112\314\005\000\125\363\246\116\031\000\000\000";
  const std::string one(other, sizeof other - 1);
  CHECK(io::unpackText(one) == "packed by another program");
  CHECK(io::unpackText(one + one) == "packed by another programpacked by another program");
  CHECK(io::unpackText(io::packText("ours, ") + one) == "ours, packed by another program");
  // Cut short, or with a wrong byte: an error, not a wrong file.
  const std::string p = io::packText(noise);
  CHECK_THROWS_AS(io::unpackText(p.substr(0, p.size() / 2)), std::runtime_error);
  CHECK_THROWS_AS(io::unpackText(one.substr(0, one.size() - 5)), std::runtime_error);
  for (std::size_t at : {std::size_t(300), p.size() / 3, p.size() - 6}) {
    std::string bad = p;
    bad[at] = char(bad[at] ^ 0x55);
    CHECK_THROWS_AS(io::unpackText(bad), std::runtime_error);
  }
}

TEST_CASE("an .ish file is packed, an .akr file is plain text, and either opens by either name") {
  Document d;
  CommandSession::runLine(d, "Box 0,0,0 300,200 18");
  CommandSession::runLine(d, "Cylinder 150,100,-1 10 20");
  for (auto id : d.objectIds()) meshForDisplay(d.get(id)->shape);
  io::saveAkr(d, tmp("packed.ish")), io::saveAkr(d, tmp("plain.akr"));
  const std::string packed = bytesOf(tmp("packed.ish")), plain = bytesOf(tmp("plain.akr"));
  CHECK(io::isPacked(packed));
  CHECK(plain[0] == '{');
  CHECK((io::unpackText(packed) == plain));
  CHECK(packed.size() * 3 < plain.size());
  // As a version up to 0.6.3 wrote it, and as someone may have renamed it.
  std::ofstream(tmp("older.ish"), std::ios::binary) << plain;
  std::ofstream(tmp("renamed.akr"), std::ios::binary) << packed;
  for (const char* name : {"packed.ish", "plain.akr", "older.ish", "renamed.akr"}) {
    CAPTURE(name);
    Document e;
    io::loadAkr(e, tmp(name));
    REQUIRE(e.objectCount() == 2);
    CHECK(geom::volume(e.get(e.objectIds()[0])->shape) == doctest::Approx(300 * 200 * 18));
  }
  std::ofstream(tmp("cut.ish"), std::ios::binary) << packed.substr(0, packed.size() / 2);
  Document e;
  CHECK_THROWS_AS(io::loadAkr(e, tmp("cut.ish")), std::exception);
}

TEST_CASE("STEP keeps every object a part of its own, with its size and place") {
  Document d;
  d.begin("Make");
  for (int i = 0; i < 40; ++i) d.addShape(BRepPrimAPI_MakeBox(gp_Pnt(i * 50, 0, 0), 10 + i, 20, 30).Shape());
  d.commit();
  io::exportStep(d, tmp("many.step"), {});
  const std::string text = bytesOf(tmp("many.step"));
  std::size_t products = 0;
  for (std::size_t at = 0; (at = text.find("PRODUCT(", at)) != std::string::npos; ++at) products += text[at - 1] == ' ' || text[at - 1] == '=';
  CHECK(products == 40);
  Document e;
  io::importStep(e, tmp("many.step"));
  REQUIRE(e.objectCount() == 40);
  std::vector<double> sizes;
  for (auto id : e.objectIds()) sizes.push_back(geom::volume(e.get(id)->shape));
  std::sort(sizes.begin(), sizes.end());
  for (int i = 0; i < 40; ++i) CHECK(sizes[std::size_t(i)] == doctest::Approx((10 + i) * 20 * 30));
  const BBox a = d.boundingBox(), b = e.boundingBox();
  CHECK((a.min - b.min).length() < 1e-3);
  CHECK((a.max - b.max).length() < 1e-3);
}

TEST_CASE("draft: the search tree finds what looking at everything finds, in the same order, while the drawing changes") {
  using namespace ak::draft;
  std::mt19937 r(11);
  std::uniform_real_distribution<double> u(0, 100000);
  auto any = [&] {
    const P2 p{u(r), u(r)};
    return r() % 2 ? makeLine(p, p + P2{u(r) / 200 - 250, u(r) / 200 - 250}) : r() % 40 ? makeCircle(p, u(r) / 1000) : makeText(p, "A-12", 250);
  };
  MemDb db;
  db.begin("Make");
  std::vector<Id> ids;
  for (int i = 0; i < 9000; ++i) ids.push_back(db.add(any()));
  db.commit();
  auto everything = [&](const Box2& b) {
    std::vector<Id> out;
    for (Id id : db.order())
      if (db.box(id).overlaps(b) && db.visible(id)) out.push_back(id);
    return out;
  };
  int byTree = 0;
  auto same = [&](int times) {
    bool ok = true;
    for (int i = 0; i < times; ++i) {
      const P2 p{u(r), u(r)};
      const Box2 b = i % 7 ? Box2{p, p + P2{3000, 2000}} : Box2{{-1e6, -1e6}, {1e6, 1e6}};
      std::vector<Id> found;
      byTree += db.lookUp(b, found);
      ok &= db.inBox(b) == everything(b);
    }
    return ok;
  };
  CHECK(same(60));
  CHECK(byTree > 30);
  auto change = [&](const char* what, auto&& f) {
    CAPTURE(what);
    db.begin(what), f();
    CHECK(same(3));   // half way through a command
    db.commit();
    CHECK(same(8));
  };
  change("move", [&] { for (int i = 0; i < 300; ++i) db.set(ids[std::size_t(r() % ids.size())], any()); });
  change("add", [&] { for (int i = 0; i < 200; ++i) ids.push_back(db.add(any())); });
  byTree = 0;
  CHECK(same(5));
  CHECK(byTree == 5);   // still the first one
  change("erase", [&] { for (int i = 0; i < 100; ++i) db.erase(ids[std::size_t(r() % ids.size())]); });
  change("all of it", [&] {
    for (int i = 0; i < 50; ++i) db.set(ids[std::size_t(r() % ids.size())], any()), db.erase(ids[std::size_t(r() % ids.size())]), ids.push_back(db.add(any()));
  });
  for (int i = 0; i < 4; ++i) {
    CHECK(db.undo());
    CHECK(same(40));
  }
  for (int i = 0; i < 4; ++i) {
    CHECK(db.redo());
    CHECK(same(30));
  }
  db.begin("Given up");
  db.erase(ids[10]), db.set(ids[20], any()), db.add(any());
  db.rollback();
  CHECK(same(40));
  auto order = db.order();
  std::reverse(order.begin(), order.end());
  db.setOrder(order);
  CHECK(same(40));
  Tables t = db.tables();
  t.layers[0].on = false;
  db.setTables(t);
  CHECK(db.inBox({{-1e6, -1e6}, {1e6, 1e6}}).empty());
  t.layers[0].on = true;
  db.setTables(t);
  db.hidden.insert(db.order()[5]);
  CHECK(same(40));
  db.space = "A1";
  CHECK(same(5));
  db.space = "";
  CHECK(same(40));
}

TEST_CASE("a mesh without its triangles gets the same ones back, and a moved one is where the moved shape is") {
  Document d;
  CommandSession::runLine(d, "Box 0,0,0 60,40 25");
  CommandSession::runLine(d, "Cylinder 30,20,-1 12 40");
  const auto ids = d.objectIds();
  CommandSession::runLine(d, "BooleanDifference #" + std::to_string(ids[0]) + " enter #" + std::to_string(ids[1]));
  const TopoDS_Shape s = d.get(d.objectIds()[0])->shape;
  const DisplayMesh whole = tessellate(s);
  REQUIRE(whole.triangleCount() > 20);
  DisplayMesh lean = whole;
  lean.dropFaces();
  CHECK(lean.triangleCount() == 0);
  CHECK(lean.bytes() * 3 < whole.bytes() * 2);
  CHECK(lean.edgePoints == whole.edgePoints);
  addFaces(lean, s);
  CHECK(lean.positions == whole.positions);
  CHECK(lean.normals == whole.normals);
  CHECK(lean.indices == whole.indices);
  CHECK(lean.triangleFace == whole.triangleFace);
  gp_Trsf turn, shift;
  turn.SetRotation(gp_Ax1(gp_Pnt(10, 0, 0), gp_Dir(1, 2, 3)), 0.7), shift.SetTranslation(gp_Vec(5000, -300, 20));
  const gp_Trsf at = shift.Multiplied(turn);
  const DisplayMesh a = moved(whole, at), b = tessellate(s.Moved(TopLoc_Location(at)));
  REQUIRE(a.positions.size() == b.positions.size());
  CHECK(a.indices == b.indices);
  CHECK(a.segmentEdge == b.segmentEdge);
  auto far = [](const DisplayMesh& p, const DisplayMesh& q, const std::vector<float>& v, const std::vector<float>& w) {
    double most = 0;
    for (std::size_t i = 0; i + 2 < v.size(); i += 3)
      most = std::max(most, (p.origin + Vec3{v[i], v[i + 1], v[i + 2]} - q.origin - Vec3{w[i], w[i + 1], w[i + 2]}).length());
    return most;
  };
  CHECK(far(a, b, a.positions, b.positions) < 1e-4);
  CHECK(far(a, b, a.edgePoints, b.edgePoints) < 1e-4);
  for (std::size_t i = 0; i < a.normals.size(); ++i) CHECK(std::abs(a.normals[i] - b.normals[i]) < 1e-4);
  for (std::size_t i = 0; i < a.vertices.size(); ++i) CHECK((a.vertices[i] - b.vertices[i]).length() < 1e-9);
}
