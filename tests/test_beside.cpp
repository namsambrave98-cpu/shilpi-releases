// Files written beside the window: from a copy of the model that nothing in the window touches, the same file as
// without it, and nothing left behind by one that was stopped.
#include "steel_helpers.hpp"
#include "test_tmp.hpp"

#include "../app/src/beside.hpp"

#include <akriti/bim.hpp>
#include <akriti/blocks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/later.hpp>
#include <akriti/mesh.hpp>
#include <akriti/tessellate.hpp>

#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace ak;
using namespace steeltest;
namespace fs = std::filesystem;

namespace {
std::string tmp(const std::string& name) { return std::string(AKRITI_TEST_TMP) + "/" + name; }
std::string textOf(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
std::string dataOf(const fs::path& p) {  // without the heading, which holds the time
  const std::string t = textOf(p);
  const auto at = t.find("DATA;");
  return at == std::string::npos ? std::string() : t.substr(at);
}
// The window's place, as the app fills it.
struct Taker {
  app::Beside beside;
  Taker() {
    work::setBehind([this](const std::string& what, std::function<std::string()> fn) { return beside.add(what, std::move(fn)), true; });
  }
  ~Taker() { work::setBehind({}); }
};
// A command as the person types it in the window, not as a script gives it.
std::string typed(Document& d, const std::string& line) {
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said += m + "\n"; });
  s.byHand = true;
  if (s.start(line) == CommandSession::Status::Collecting) s.finishWithDefaults();
  return said;
}
}  // namespace

TEST_CASE("the copy for another thread shares no triangles with the window") {
  Document d;
  run(d, "Box 0,0,0 100 50 20");
  const ObjectId box = d.objectIds().front();
  run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 9000,0,0 enter");
  run(d, "Cylinder 400,0,0 30 80");
  const ObjectId cylinder = d.objectIds().back();
  run(d, "Block #" + std::to_string(cylinder) + " enter 400,0,0 Peg");
  run(d, "Insert Peg 700,0,0");
  run(d, "Insert Peg 900,0,0");
  const auto copy = later::copyOf(d);
  CHECK(copy->objectCount() == d.objectCount());
  CHECK_FALSE(copy->canUndo());
  const void* peg = nullptr;
  int pegs = 0;
  for (ObjectId id : d.objectIds()) {
    const auto mine = d.get(id), theirs = copy->get(id);
    REQUIRE(theirs);
    if (mine->steel) {
      CHECK(mine == theirs);  // its picture is a polygon mesh, which never changes
      continue;
    }
    if (mine->shape.flat()) CHECK(theirs->shape.key() == mine->shape.key());  // the numbers never change, so they are shared
    CHECK_FALSE(theirs->shape.get().IsPartner(mine->shape.get()));
    CHECK(geom::volume(theirs->shape) == doctest::Approx(geom::volume(mine->shape)));
    if (!mine->block) continue;
    // All uses of a block still stand on one shape.
    const TopoDS_Shape inner = TopoDS_Iterator(theirs->shape).Value();
    CHECK((!peg || peg == inner.TShape().get()));
    peg = inner.TShape().get(), ++pegs;
  }
  CHECK(pegs >= 2);
  // Meshing one leaves the other bare.
  tessellate(copy->get(box)->shape);
  TopLoc_Location at;
  CHECK(BRep_Tool::Triangulation(TopoDS::Face(TopExp_Explorer(d.get(box)->shape, TopAbs_FACE).Current()), at).IsNull());
}

TEST_CASE("only what the person does in the window goes beside it") {
  Document d;
  run(d, "Box 0,0,0 100 50 20");
  const std::string path = tmp("by-hand.ifc");
  fs::remove(path);
  CHECK(typed(d, "ExportIFC \"" + path + "\"").find("1 elements") != std::string::npos);  // no window
  CHECK(fs::exists(path));
  Taker w;
  fs::remove(path);
  run(d, "ExportIFC \"" + path + "\"");  // a script: the file is there when the command ends
  CHECK(fs::exists(path));
  CHECK_FALSE(w.beside.busy());
  fs::remove(path);
  CHECK(typed(d, "ExportIFC \"" + path + "\"").find("go on working") != std::string::npos);
  REQUIRE(w.beside.wait(std::chrono::seconds(30)));
  CHECK(fs::exists(path));
  const auto said = w.beside.said();
  REQUIRE(said.size() == 1);
  CHECK(said[0].find("1 elements") != std::string::npos);
  CHECK(w.beside.said().empty());
  // One that cannot be written says so.
  typed(d, "ExportIFC \"" + tmp("no-such-folder/x.ifc") + "\"");
  REQUIRE(w.beside.wait(std::chrono::seconds(30)));
  CHECK(w.beside.said().at(0).find("failed") != std::string::npos);
}

TEST_CASE("a file written beside the window is the same file, whatever is drawn meanwhile") {
  Document d;
  d.setNote("akriti.docid", "one");
  for (int i = 0; i < 12; ++i) {
    const std::string x = std::to_string(i * 200);
    run(d, "Box " + x + ",0,0 100 50 20");
    run(d, "Cylinder " + x + ",300,0 30 80");
    run(d, "Sphere " + x + ",600,0 40");
  }
  run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 0,3000,0 enter");
  run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 6000,3000,0 enter");
  run(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,3000,4000 6000,3000,4000");
  run(d, "SteelNumber");
  run(d, "SteelCreateDrawings W");
  const std::string ifc = tmp("plain.ifc"), step = tmp("plain.step"), ifc2 = tmp("beside.ifc");
  const fs::path drawings = tmp("plain-drawings"), drawings2 = tmp("beside-drawings"), nc = tmp("plain-nc"), nc2 = tmp("beside-nc");
  for (auto& p : {drawings, drawings2, nc, nc2}) fs::remove_all(p);
  run(d, "ExportIFC \"" + ifc + "\"");
  run(d, "SteelExportDrawings Format=dxf Drawings=all \"" + drawings.generic_string() + "\"");
  run(d, "ExportNC \"" + nc.generic_string() + "\"");
  Taker w;
  typed(d, "ExportIFC \"" + ifc2 + "\"");
  typed(d, "SteelExportDrawings Format=dxf Drawings=all \"" + drawings2.generic_string() + "\"");
  typed(d, "ExportNC \"" + nc2.generic_string() + "\"");
  // Meanwhile the window shows, changes and takes away all there is.
  int rounds = 0;
  do {
    for (auto& [id, o] : d.state().objects)
      if (!o->steel) tessellate(o->shape, {.linearDeflection = 0.2 + 0.05 * (rounds % 5)});
    run(d, "Move all enter 0,0,0 0,0,1");
    ++rounds;
  } while (!w.beside.wait(std::chrono::milliseconds(1)) && rounds < 2000);
  run(d, "SelAll");
  run(d, "Delete");
  REQUIRE(w.beside.wait(std::chrono::seconds(60)));
  for (auto& s : w.beside.said()) CHECK_MESSAGE(s.find("Wrote") == 0, s);
  CHECK(!dataOf(ifc).empty());
  CHECK((dataOf(ifc) == dataOf(ifc2)));
  auto same = [](const fs::path& a, const fs::path& b) {
    int n = 0;
    for (auto& f : fs::directory_iterator(a)) {
      CHECK_MESSAGE((textOf(f.path()) == textOf(b / f.path().filename())), f.path().string());
      ++n;
    }
    return n;
  };
  CHECK(same(drawings, drawings2) >= 2);
  CHECK(same(nc, nc2) >= 2);
}

TEST_CASE("one that is stopped leaves the older file as it was") {
  const std::string path = tmp("stopped.ifc");
  {
    std::ofstream(path) << "the older file";
  }
  Document d;
  run(d, "Box 0,0,0 100 50 20");
  app::Beside b;
  std::atomic<bool> begun{false};
  b.add("Writing stopped.ifc", [&] {
    later::whole(path, [&](const std::string& part) {
      std::ofstream(part) << "half";
      begun = true;
      while (true) work::check(), std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    return std::string();
  });
  b.add("The next", [] { return std::string("never"); });
  while (!begun) std::this_thread::yield();
  const auto now = b.now();
  REQUIRE(now);
  CHECK(now->what == "Writing stopped.ifc");
  CHECK(now->waiting == 1);
  b.stop();
  REQUIRE(b.wait(std::chrono::seconds(10)));
  const auto said = b.said();
  REQUIRE(said.size() == 2);
  for (auto& s : said) CHECK(s.find("stopped") != std::string::npos);
  CHECK(textOf(path) == "the older file");
  CHECK_FALSE(fs::exists(tmp("stopped.part.ifc")));
}
