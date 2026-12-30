// A sculpt beside the model: written into it, changed from outside by an AI's scripts, undone across both,
// left and taken up again.
#include <akriti/ai/toolbox.hpp>
#include <akriti/sculpt/in_model.hpp>

#include <doctest.h>

#include <cmath>
#include <functional>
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
