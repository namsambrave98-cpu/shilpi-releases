// A sculpt beside the model: written into it, changed from outside by an AI's scripts, undone across both,
// left and taken up again.
#include "sculpt_crossings.hpp"

#include <akriti/ai/toolbox.hpp>
#include <akriti/sculpt/in_model.hpp>

#include <doctest.h>

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <random>

using namespace ak;
namespace sc = ak::sculpt;

namespace {

TopoDS_Shape ballShape(double r, const Vec3& at = {}) { return mesh::toShape(mesh::quadBall({at}, {r, r, r}, 12)); }

// The app's side, as AiScreen has it: the sculpt goes into the model before a tool looks, and takes over
// afterwards what the tool did.
struct Host : ai::Host {
  Document d;
  graph::Graph g;
  std::unique_ptr<sc::InModel> w;
  Document& doc() override { return d; }
  graph::Graph& graph() override { return g; }
  void prepare() override {
    if (w) w->keep(d);
  }
};
const ai::Caller claude{"Claude", "/opt/claude", false};

struct Bench {
  Host h;
  ai::ToolBox t{h};
  ObjectId id;
  Bench() {
    id = h.d.addShape(ballShape(100, {500, 0, 0}));
    h.w = std::make_unique<sc::InModel>(h.d, std::vector<ObjectId>{id});
  }
  sc::Session& s() { return h.w->session(); }
  ai::json run(const std::string& code) {
    auto r = t.call("run_script", {{"code", code}, {"label", "step"}}, claude).data;
    h.w->follow(h.d);
    return r;
  }
  // The document's mesh and the sculpted one are the same surface.
  float apart() {
    auto o = h.d.get(h.w->id());
    REQUIRE(o);
    const auto a = sc::fromMesh(*mesh::of(o->shape), h.w->origin()), b = s().finest();
    if (a.v.size() != b.v.size()) return 1e9f;
    float far = 0;
    for (std::size_t i = 0; i < a.v.size(); ++i) far = std::max(far, (a.v[i] - b.v[i]).length());
    return far;
  }
};

void begin(sc::Session& s, sc::Brush brush = sc::Brush::Standard) {
  sc::BrushSettings b;
  b.brush = brush, b.radius = 40, b.intensity = 0.6f;
  s.beginStroke(b, {}, {});
}
void dabs(sc::Session& s, float y = 0) {
  const sc::Box3 box = s.box();
  const sc::V3 mid = (box.lo + box.hi) * 0.5f;
  for (int i = 0; i < 6; ++i) {
    sc::Hit h;
    if (!s.raycast({mid.x - 15 + float(i) * 6, mid.y + y, box.hi.z + 300}, {0, 0, -1}, h)) continue;
    sc::Dab d;
    d.centre = h.point, d.view = {0, 0, 1}, d.up = {0, 1, 0};
    s.dab(d);
  }
}
void stroke(sc::Session& s, float y = 0) { begin(s), dabs(s, y), s.endStroke(); }

bool same(const std::vector<sc::V3>& a, const std::vector<sc::V3>& b, float eps = 0) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (!((a[i] - b[i]).length() <= eps)) return false;
  return true;
}
std::size_t objects(const Document& d) { return d.objectCount(); }

}  // namespace

TEST_CASE("sculpt in the model: an AI sees the work so far, and all sculpting is one step") {
  Bench b;
  const auto start = b.h.d.undoStamp();
  stroke(b.s());
  CHECK(b.h.w->behind());
  b.t.call("get_model", ai::json::object(), claude);
  CHECK(!b.h.w->behind());
  CHECK(b.apart() < 1e-3f);
  CHECK(b.h.d.undoLabel() == "Sculpt");
  const auto step = b.h.d.undoStamp();
  stroke(b.s(), 10);
  b.t.call("get_model", ai::json::object(), claude);
  stroke(b.s(), 20);
  CHECK(b.h.w->keep(b.h.d));
  CHECK(b.h.d.undoStamp() == step);
  CHECK(b.apart() < 1e-3f);
  // Reading twice writes once.
  const auto revision = b.h.d.get(b.id)->revision;
  b.t.call("get_model", ai::json::object(), claude);
  CHECK(b.h.d.get(b.id)->revision == revision);
  b.h.d.undo();
  CHECK(b.h.d.undoStamp() == start);
}

TEST_CASE("sculpt in the model: painting a mask changes nothing in the document") {
  Bench b;
  const auto content = b.h.d.contentCounter();
  b.s().fillMask(1);
  CHECK(b.h.w->behind());
  CHECK(b.h.w->keep(b.h.d));
  CHECK(!b.h.w->behind());
  CHECK(b.h.d.contentCounter() == content);
}

TEST_CASE("sculpt in the model: a stroke under way is not cut short") {
  Bench b;
  begin(b.s());
  dabs(b.s());
  const auto content = b.h.d.contentCounter();
  CHECK(!b.h.w->keep(b.h.d));
  CHECK(b.s().stroking());
  CHECK(b.h.d.contentCounter() == content);
  b.s().endStroke();
  CHECK(b.h.w->keep(b.h.d));
}

TEST_CASE("sculpt in the model: undo goes back through strokes and an AI's steps in their order") {
  Bench b;
  const auto p0 = b.s().positions();
  stroke(b.s());
  const auto p1 = b.s().positions();
  b.run("cad.Box([0,0,0],[10,10],10)");
  REQUIRE(objects(b.h.d) == 2);
  CHECK(b.s().undoDepth() == 1);  // nothing of the mesh changed
  stroke(b.s(), 15);
  const auto p2 = b.s().positions();
  b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,0,50])");
  const auto p3 = b.s().positions();
  CHECK(std::abs(p3[0].z - p2[0].z - 50) < 1e-2f);
  CHECK(b.apart() < 1e-2f);
  stroke(b.s(), -15);

  std::string said;
  auto undo = [&] { return said.clear(), b.h.w->undo(b.h.d, &said); };
  REQUIRE(undo());
  CHECK(said.empty());
  CHECK(same(b.s().positions(), p3));
  REQUIRE(undo());
  CHECK(said.find("step") != std::string::npos);
  CHECK(same(b.s().positions(), p2));
  CHECK(objects(b.h.d) == 2);
  CHECK(b.apart() < 1e-2f);
  REQUIRE(undo());
  CHECK(same(b.s().positions(), p1));
  REQUIRE(undo());  // the box
  CHECK(objects(b.h.d) == 1);
  CHECK(same(b.s().positions(), p1));
  REQUIRE(undo());
  CHECK(same(b.s().positions(), p0));
  CHECK(!undo());
  CHECK(b.h.w->keep(b.h.d));
  CHECK(b.apart() < 1e-3f);
}

TEST_CASE("sculpt in the model: redo brings strokes and an AI's steps back") {
  Bench b;
  stroke(b.s());
  b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,0,50])");
  const auto p1 = b.s().positions();
  b.run("cad.Box([0,0,0],[10,10],10)");
  std::string said;
  REQUIRE(b.h.w->undo(b.h.d));
  REQUIRE(b.h.w->undo(b.h.d));
  CHECK(objects(b.h.d) == 1);
  REQUIRE(b.h.w->redo(b.h.d, &said));
  CHECK(!said.empty());
  CHECK(same(b.s().positions(), p1));
  CHECK(b.apart() < 1e-2f);
  REQUIRE(b.h.w->redo(b.h.d));
  CHECK(objects(b.h.d) == 2);
  CHECK(!b.h.w->redo(b.h.d));
  // Sculpting on from an earlier place lets go of what was undone.
  REQUIRE(b.h.w->undo(b.h.d));
  REQUIRE(b.h.w->undo(b.h.d));
  stroke(b.s(), 20);
  REQUIRE(b.h.w->undo(b.h.d));
  REQUIRE(b.h.w->redo(b.h.d));
  CHECK(objects(b.h.d) == 1);
  CHECK(!b.h.w->redo(b.h.d));
}

TEST_CASE("sculpt in the model: levels, mask and groups stay when an AI only moves the mesh") {
  Bench b;
  REQUIRE(b.s().divide());
  REQUIRE(b.s().goTo(1));
  b.s().fillMask(0.5f);
  REQUIRE(b.s().groupVisible() > 0);
  stroke(b.s());
  const auto fine = b.s().finest().v;
  const auto here = b.s().positions();
  b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,30,0])");
  CHECK(b.s().levels() == 2);
  CHECK(b.s().level() == 1);
  CHECK(b.s().mesh().maskAt(0) == doctest::Approx(0.5f));
  CHECK(b.s().groupOf(0) > 0);
  CHECK(b.s().finest().v[5].y - fine[5].y == doctest::Approx(30).epsilon(1e-3));
  CHECK(b.apart() < 1e-2f);
  REQUIRE(b.h.w->undo(b.h.d));  // one step for the person, whatever the session needed
  CHECK(same(b.s().positions(), here));
  CHECK(b.s().level() == 1);
}

TEST_CASE("sculpt in the model: an AI's own brush stroke keeps the levels, and is one step among the person's") {
  Bench b;
  REQUIRE(b.s().divide());
  const int levels = b.s().levels();
  REQUIRE(levels == 2);
  stroke(b.s());
  const auto mine = b.s().finest().v;
  b.run("cad.SculptStroke(object('#" + std::to_string(b.id) + "'), [[600,0,0],[598,20,0]], {Brush:'Clay', Radius:30, Strength:80})");
  CHECK(b.s().levels() == levels);
  CHECK(b.apart() < 1e-3f);
  CHECK_FALSE(same(b.s().finest().v, mine, 0.5f));
  CHECK(b.h.w->undo(b.h.d));
  CHECK(same(b.s().finest().v, mine, 1e-3f));
}

TEST_CASE("sculpt in the model: symmetry goes along when an AI moves, turns or sizes the mesh") {
  Bench b;
  const std::string me = "object('#" + std::to_string(b.id) + "')";
  b.run("cad.Move(" + me + ",[0,0,0],[200,0,0])");
  CHECK((b.h.w->middle() - sc::V3{200, 0, 0}).length() < 1e-2f);
  b.run("cad.Scale(" + me + ",[500,0,0],2)");
  CHECK((b.h.w->middle() - sc::V3{400, 0, 0}).length() < 1e-2f);
  REQUIRE(b.h.w->undo(b.h.d));
  CHECK((b.h.w->middle() - sc::V3{200, 0, 0}).length() < 1e-2f);
  stroke(b.s());
  CHECK((b.h.w->middle() - sc::V3{200, 0, 0}).length() < 1e-2f);
}

TEST_CASE("sculpt in the model: a move by an AI is no part of the layer being recorded") {
  Bench b;
  b.s().addLayer("A");
  b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,0,50])");
  const auto moved = b.s().positions();
  stroke(b.s());
  b.s().stopRecording();
  REQUIRE(b.s().setLayerStrength(0, 0));
  CHECK(same(b.s().positions(), moved, 1e-3f));
}

TEST_CASE("sculpt in the model: new faces from an AI are one step to take back") {
  Bench b;
  REQUIRE(b.s().divide());
  stroke(b.s());
  const auto fine = b.s().finest();
  b.s().fillMask(1);
  REQUIRE(b.s().groupVisible() > 0);
  b.run("cad.DecimationMaster(object('#" + std::to_string(b.id) + "'))");
  CHECK(b.s().triangles() < fine.t.size());
  CHECK(b.apart() < 1e-2f);
  CHECK(b.s().groupOf(0) > 0);  // the document has no groups or mask: they come from the mesh there was
  CHECK(b.s().mesh().maskAt(0) == doctest::Approx(1));
  b.s().fillMask(0);
  stroke(b.s());
  REQUIRE(b.h.w->keep(b.h.d));
  CHECK(b.apart() < 1e-2f);
  REQUIRE(b.h.w->undo(b.h.d));
  REQUIRE(b.h.w->undo(b.h.d));
  REQUIRE(b.h.w->undo(b.h.d));
  CHECK(b.s().levels() == 2);
  CHECK(same(b.s().finest().v, fine.v));
  CHECK(b.h.w->keep(b.h.d));
  CHECK(b.apart() < 1e-3f);
}

TEST_CASE("sculpt in the model: an AI's own undo comes into the sculpt too") {
  Bench b;
  stroke(b.s());
  const auto p1 = b.s().positions();
  b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,0,50])");
  b.run("undo()");
  CHECK(same(b.s().positions(), p1, 1e-3f));
  CHECK(b.apart() < 1e-2f);
  // Its step is gone from the document, so the person's undo is about the mesh alone.
  stroke(b.s(), 10);
  while (b.h.w->undo(b.h.d)) {}
  CHECK(b.h.w->keep(b.h.d));
  CHECK(b.apart() < 1e-3f);
}

TEST_CASE("sculpt in the model: a script that fails leaves the sculpt alone") {
  Bench b;
  stroke(b.s());
  const auto depth = b.s().undoDepth();
  CHECK_THROWS(b.run("cad.Move(object('#" + std::to_string(b.id) + "'),[0,0,0],[0,0,50]); nothing()"));
  CHECK(b.h.w->follow(b.h.d) == sc::InModel::Followed::Same);
  CHECK(b.s().undoDepth() == depth);
  CHECK(b.apart() < 1e-3f);
}

TEST_CASE("sculpt in the model: a new name, layer or colour is no step of the sculpt") {
  Bench b;
  stroke(b.s());
  b.run("object('#" + std::to_string(b.id) + "').name = 'Head'");
  CHECK(b.s().undoDepth() == 1);
  stroke(b.s(), 10);
  REQUIRE(b.h.w->keep(b.h.d));
  CHECK(b.h.d.get(b.id)->name == "Head");
}

TEST_CASE("sculpt in the model: left and taken up again with everything it had") {
  Bench b;
  REQUIRE(b.s().divide());
  stroke(b.s());
  stroke(b.s(), 10);
  REQUIRE(b.h.w->keep(b.h.d));
  const auto depth = b.s().undoDepth();
  // Outside: something else is made, and the mesh is moved.
  b.h.d.addShape(ballShape(5));
  auto o = b.h.d.get(b.id);
  b.h.d.replaceShape(b.id, mesh::toShape(mesh::mapped(*mesh::of(o->shape), [](const Vec3& p) { return p + Vec3{0, 0, 40}; })), o->names);
  REQUIRE(b.h.w->enter(b.h.d));
  CHECK(b.s().levels() == 2);
  CHECK(b.s().undoDepth() == depth + 1);
  CHECK(b.apart() < 1e-2f);
  // The next work is a step of its own, not one with what was done before leaving.
  const auto was = b.h.d.undoStamp();
  stroke(b.s(), -10);
  REQUIRE(b.h.w->keep(b.h.d));
  CHECK(b.h.d.undoStamp() > was);
  CHECK(objects(b.h.d) == 2);
  // Undo outside takes that visit back, and the sculpt follows on coming in.
  b.h.d.undo();
  REQUIRE(b.h.w->enter(b.h.d));
  CHECK(b.apart() < 1e-2f);
  // Other faces: a new sculpt has to be begun.
  b.h.d.replaceShape(b.id, ballShape(70), {});
  CHECK(!b.h.w->enter(b.h.d));
}

TEST_CASE("sculpt in the model: thrown away on purpose, and even that can be undone") {
  Bench b;
  const auto first = mesh::of(b.h.d.get(b.id)->shape);
  stroke(b.s());
  const auto worked = b.s().positions();
  REQUIRE(b.h.w->discard(b.h.d));
  CHECK(mesh::of(b.h.d.get(b.id)->shape)->v == first->v);
  CHECK(!b.h.w->enter(b.h.d));  // begun anew, not with what was thrown away
  b.h.d.undo();
  REQUIRE(b.h.w->enter(b.h.d));
  CHECK(same(b.s().positions(), worked));
  CHECK(b.apart() < 1e-3f);
  CHECK(!b.h.w->discard(b.h.d));  // nothing since coming in
}

TEST_CASE("sculpt in the model: the mesh deleted meanwhile, and brought back") {
  Bench b;
  stroke(b.s());
  b.t.call("run_script", {{"code", "cad.Delete(object('#" + std::to_string(b.id) + "'))"}}, claude);
  CHECK(b.h.w->follow(b.h.d) == sc::InModel::Followed::Gone);
  CHECK(!b.h.w->behind());  // the document had it all before the script ran
  b.h.d.undo();
  REQUIRE(b.h.w->enter(b.h.d));
  CHECK(b.s().undoDepth() == 1);
  CHECK(b.apart() < 1e-3f);
}

TEST_CASE("sculpt in the model: several meshes become one, and come back when thrown away") {
  Host h;
  const auto a = h.d.addShape(ballShape(100)), c = h.d.addShape(ballShape(60, {150, 0, 0}));
  h.w = std::make_unique<sc::InModel>(h.d, std::vector<ObjectId>{a, c});
  stroke(h.w->session());
  REQUIRE(h.w->keep(h.d));
  CHECK(objects(h.d) == 1);
  CHECK(h.w->ids() == std::vector<ObjectId>{a});
  REQUIRE(h.w->discard(h.d));
  CHECK(objects(h.d) == 2);
  CHECK(h.d.get(c));
  h.d.undo();
  CHECK(objects(h.d) == 1);
}

TEST_CASE("sculpt in the model: any order of strokes, scripts, undo and coming and going") {
  for (unsigned seed = 1; seed <= 12; ++seed) {
    CAPTURE(seed);
    std::mt19937 r(seed);
    Bench b;
    const auto first = b.s().positions();
    const std::string me = "object('#" + std::to_string(b.id) + "')";
    for (int i = 0; i < 40; ++i) {
      CAPTURE(i);
      const int what = int(r() % 12);
      CAPTURE(what);
      if (what < 4) stroke(b.s(), float(int(r() % 60)) - 30);
      else if (what == 4) b.run("cad.Move(" + me + ",[0,0,0],[" + std::to_string(int(r() % 9)) + ",0,3])");
      else if (what == 5) b.run("cad.Box([0,0,0],[10,10],10)");
      else if (what == 6) b.run("cad.DivideMesh(" + me + ",{})"), b.s().triangles() > 60000 ? b.run("cad.DecimationMaster(" + me + ")") : ai::json();
      else if (what == 7 || what == 8) b.h.w->undo(b.h.d);
      else if (what == 9) b.h.w->redo(b.h.d);
      else if (what == 10) {
        REQUIRE(b.h.w->keep(b.h.d));
        REQUIRE(b.h.w->enter(b.h.d));
      } else b.t.call("get_model", ai::json::object(), claude);
      if (r() % 3 == 0) {
        REQUIRE(b.h.w->keep(b.h.d));
        CHECK(b.apart() < 1e-2f);
      }
    }
    while (b.h.w->undo(b.h.d)) {}
    CHECK(same(b.s().positions(), first));
    REQUIRE(b.h.w->keep(b.h.d));
    CHECK(b.apart() < 1e-2f);
  }
}

// ---- polygroups in the document ------------------------------------------------------------------------

namespace {
// A large ball and a small one just above it, two objects sculpted together.
struct Pair {
  Host h;
  ai::ToolBox t{h};
  ObjectId a, c;
  Pair() {
    a = h.d.addShape(mesh::toShape(mesh::quadBall({{0, 0, 0}}, {100, 100, 100}, 48)));
    c = h.d.addShape(mesh::toShape(mesh::quadBall({{0, 0, 142}}, {40, 40, 40}, 24)));
    Object o = *h.d.get(c);
    o.name = "Bead";
    h.d.replace(c, std::move(o));
    h.w = std::make_unique<sc::InModel>(h.d, std::vector<ObjectId>{a, c});
  }
  sc::Session& s() { return h.w->session(); }
  ai::json run(const std::string& code) {
    auto r = t.call("run_script", {{"code", code}, {"label", "step"}}, claude).data;
    h.w->follow(h.d);
    return r;
  }
  std::string me() const { return "object('#" + std::to_string(a) + "')"; }
  int groupAt(const sc::V3& from, const sc::V3& dir) {
    sc::Hit hit;
    return s().raycast(from, dir, hit) ? s().groupOf(hit.face) : -1;
  }
  // The top of the large ball is pulled up into the small one, from beside it.
  void pull(bool wrap = true) {
    const sc::Box3 box = s().box();
    const float unit = (box.hi.x - box.lo.x) / 200;
    const sc::V3 mid{(box.lo.x + box.hi.x) / 2, (box.lo.y + box.hi.y) / 2, box.lo.z + 200 * unit};
    sc::BrushSettings b;
    b.brush = sc::Brush::Move, b.radius = 80 * unit, b.intensity = 1, b.wrap = wrap;
    s().beginStroke(b, {}, {});
    for (int i = 0; i < 30; ++i) {
      sc::Dab d;
      d.centre = mid, d.view = {0, -1, 0.3f}, d.drag = {0, 0, float(i) * 1.5f * unit};
      s().dab(d);
    }
    s().endStroke();
  }
};
// Groups in bands from the bottom up. The document has one group for each face, so quads are not cut in two.
void bands(sc::Session& s, int n) {
  const sc::TriMesh m = s.finest();
  const sc::Box3 box = sc::bounds(m);
  std::vector<std::uint16_t> to(m.t.size());
  auto high = [&](std::size_t f) { return m.v[std::size_t(m.t[f][0])].z + m.v[std::size_t(m.t[f][1])].z + m.v[std::size_t(m.t[f][2])].z; };
  for (std::size_t f = 0; f < to.size(); ++f) {
    const std::size_t g = !m.mate.empty() && m.mate[f] >= 0 ? std::min(f, std::size_t(m.mate[f])) : f;
    to[f] = std::uint16_t(1 + std::clamp(int((high(g) / 3 - box.lo.z) / (box.hi.z - box.lo.z) * float(n)), 0, n - 1));
  }
  s.setGroups(to, {});
}
std::vector<std::uint16_t> groupsOf(const sc::Session& s) { return s.finest().group; }
}  // namespace

TEST_CASE("sculpt in the model: meshes opened together keep clear of each other, also after leaving and an AI's change") {
  Pair p;
  REQUIRE(p.s().groups().size() == 2);
  CHECK(p.s().groups()[1].name == "Bead");
  REQUIRE(crossings(p.s().mesh()) == 0);
  p.pull();
  CHECK(crossings(p.s().mesh()) == 0);
  REQUIRE(p.h.w->keep(p.h.d));
  REQUIRE(p.h.w->enter(p.h.d));  // out and in again
  p.pull();
  CHECK(crossings(p.s().mesh()) == 0);
  p.run("cad.Move(" + p.me() + ",[0,0,0],[300,0,50])");
  p.run("cad.Scale(" + p.me() + ",[0,0,0],2)");
  CHECK(p.s().groups().size() == 2);
  p.pull();
  CHECK(crossings(p.s().mesh()) == 0);
  p.run("cad.DivideMesh(" + p.me() + ",{})");  // new faces: the groups are found again
  REQUIRE(p.s().groups().size() == 2);
  CHECK(p.s().groups()[1].name == "Bead");
  REQUIRE(crossings(p.s().mesh()) == 0);
  p.pull();
  CHECK(crossings(p.s().mesh()) == 0);
  p.pull(false);
  CHECK(crossings(p.s().mesh()) > 0);  // what it is about
}

TEST_CASE("sculpt in the model: polygroups are written with the object, and that alone is no undo step") {
  Pair p;
  p.pull();
  REQUIRE(p.h.w->keep(p.h.d));
  const auto text = sc::groupsText(*p.h.d.get(p.a));
  REQUIRE(!text.empty());
  const auto step = p.h.d.undoStamp();
  p.s().nameGroup(1, "Head");
  CHECK(p.h.w->behind());
  REQUIRE(p.h.w->keep(p.h.d));
  CHECK(sc::groupsText(*p.h.d.get(p.a)) != text);
  CHECK(p.h.d.undoStamp() == step);
  // Begun anew, as after the file was closed and opened.
  sc::InModel again(p.h.d, {p.a});
  CHECK(!again.behind());
  CHECK(groupsOf(again.session()).size() == groupsOf(p.s()).size());
  REQUIRE(again.session().groups().size() == 2);
  CHECK(again.session().groups()[0].name == "Head");
  CHECK(again.session().groups()[1].name == "Bead");
  CHECK(again.session().groups()[0].faces == p.s().groups()[0].faces);
  // One group only, and none: the text goes.
  p.s().mergeGroups({1, 2}, 1);
  REQUIRE(p.h.w->keep(p.h.d));
  CHECK(sc::InModel(p.h.d, {p.a}).session().groups().size() == 1);
}

TEST_CASE("sculpt in the model: polygroups follow undo in the document, on every level") {
  for (const bool levels : {false, true}) {
    CAPTURE(levels);
    Bench b;
    if (levels) REQUIRE(b.s().divide());
    stroke(b.s());
    bands(b.s(), 3);
    b.s().nameGroup(1, "One");
    REQUIRE(b.h.w->keep(b.h.d));
    const auto first = groupsOf(b.s());
    REQUIRE(b.h.w->enter(b.h.d));  // a new visit, with other groups and a step of its own
    stroke(b.s(), 10);
    b.s().groupVisible();
    if (levels) REQUIRE(b.s().goTo(1));
    REQUIRE(b.h.w->keep(b.h.d));
    REQUIRE(groupsOf(b.s()) != first);
    b.h.d.undo();
    REQUIRE(b.h.w->enter(b.h.d));
    CHECK(groupsOf(b.s()) == first);
    CHECK(b.s().groups()[0].name == "One");
    CHECK(b.s().levels() == (levels ? 2 : 1));
    if (levels) CHECK(b.s().level() == 1);
    if (levels) continue;
    b.h.d.undo();                  // to before there were any
    REQUIRE(b.h.w->enter(b.h.d));
    CHECK(b.s().groups().size() == 1);
    CHECK(b.s().groups()[0].group == 0);
    b.h.d.redo(), b.h.d.redo();
    REQUIRE(b.h.w->enter(b.h.d));
    CHECK(b.s().groups().back().faces == b.s().triangles());
    CHECK(b.s().groups().back().group > 0);
  }
}

TEST_CASE("sculpt in the model: new faces from an AI are kept with the polygroups found for them") {
  Pair p;
  p.pull();
  p.run("cad.DecimationMaster(" + p.me() + ")");
  REQUIRE(p.s().groups().size() == 2);
  CHECK(p.h.w->groupsDue());
  CHECK(!p.h.w->behind());
  const auto step = p.h.d.undoStamp();
  REQUIRE(p.h.w->keep(p.h.d));
  CHECK(!p.h.w->groupsDue());
  CHECK(p.h.d.undoStamp() == step);
  CHECK(sc::InModel(p.h.d, {p.a}).session().groups().size() == 2);
  // The AI's step is taken back whole.
  const auto few = p.s().triangles();
  REQUIRE(p.h.w->undo(p.h.d));
  CHECK(p.s().triangles() > few);
  CHECK(p.s().groups().size() == 2);
  REQUIRE(p.h.w->keep(p.h.d));
  CHECK(groupsOf(sc::InModel(p.h.d, {p.a}).session()) == groupsOf(p.s()));
}

TEST_CASE("sculpt in the model: the document has the polygroups after any order of grouping, scripts, undo and visits") {
  for (unsigned seed = 1; seed <= 12; ++seed) {
    CAPTURE(seed);
    std::mt19937 r(seed);
    Bench b;
    const std::string me = "object('#" + std::to_string(b.id) + "')";
    for (int i = 0; i < 30; ++i) {
      CAPTURE(i);
      const int what = int(r() % 13);
      CAPTURE(what);
      if (what < 2) stroke(b.s(), float(int(r() % 60)) - 30);
      else if (what == 2) bands(b.s(), 2 + int(r() % 5));
      else if (what == 3) b.s().groupVisible();
      else if (what == 4) b.s().nameGroup(1 + int(r() % 3), "n" + std::to_string(i));
      else if (what == 5) b.s().mergeGroups({1, 2, 3, 4}, 1 + int(r() % 4));
      else if (what == 6) b.run("cad.Move(" + me + ",[0,0,0],[" + std::to_string(int(r() % 9)) + ",0,3])");
      else if (what == 7) b.s().triangles() > 20000 ? b.run("cad.DecimationMaster(" + me + ")") : b.run("cad.DivideMesh(" + me + ",{})");
      else if (what == 8) b.h.w->undo(b.h.d);
      else if (what == 9) b.h.w->redo(b.h.d);
      else if (what == 10 && b.s().levels() == 1 && b.s().triangles() < 20000) b.s().divide();
      else if (what > 10) {
        REQUIRE(b.h.w->keep(b.h.d));
        if (what == 12 && b.h.d.canUndo() && b.h.d.undoLabel() == "Sculpt") b.h.d.undo();
        if (!b.h.w->enter(b.h.d)) b.h.w = std::make_unique<sc::InModel>(b.h.d, std::vector<ObjectId>{b.id});
      }
      REQUIRE(b.h.w->keep(b.h.d));
      const sc::InModel again(b.h.d, {b.id});
      auto list = [](const sc::Session& s) {
        std::map<int, std::pair<std::size_t, std::string>> out;
        for (auto& g : s.groups()) {
          if (g.faces) out[g.group] = {g.faces, g.name};
        }
        return out;
      };
      const auto mine = list(b.s()), kept = list(again.session());
      // Levels show the coarse one, so there the finest is counted.
      if (b.s().levels() == 1) {
        const bool none = mine.size() == 1 && mine.begin()->first == 0;  // a name for no faces is not kept
        if (!none) CHECK(mine == kept);
        else CHECK(kept.begin()->first == 0);
      }
    }
  }
}

TEST_CASE("sculpt in the model: discard puts the polygroups back too") {
  Bench b;
  bands(b.s(), 3);
  REQUIRE(b.h.w->discard(b.h.d));
  CHECK(sc::groupsText(*b.h.d.get(b.id)).empty());
  b.h.d.undo();
  REQUIRE(b.h.w->enter(b.h.d));
  CHECK(b.s().groups().size() > 1);
}
