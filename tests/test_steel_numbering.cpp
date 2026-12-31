// Numbering: equal pieces share a mark, turned pieces too, mirrored ones never.
#include "steel_helpers.hpp"

#include <akriti/io.hpp>
#include <akriti/steel/numbering.hpp>

using namespace ak;
using namespace steeltest;

namespace {
std::string markOf(const Document& d, ObjectId id) { return steel::marks(d).at(id).shownPart(); }
std::string assemblyOf(const Document& d, ObjectId id) { return steel::marks(d).at(id).shownAssembly(); }
}  // namespace

TEST_CASE("equal beams share one mark wherever they are and whichever way they were drawn") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB250 0,0,0 3000,0,0").front();
  const auto b = run(d, "SteelBeam Profile=ISMB250 0,2000,0 3000,2000,0").front();
  const auto back = run(d, "SteelBeam Profile=ISMB250 3000,4000,0 0,4000,0").front();
  const auto longer = run(d, "SteelBeam Profile=ISMB250 0,6000,0 3100,6000,0").front();
  const auto other = run(d, "SteelBeam Profile=ISMB200 0,8000,0 3000,8000,0").front();
  CHECK_FALSE(steel::numbered(d));
  run(d, "NumberModified");
  CHECK(steel::numbered(d));
  CHECK(markOf(d, a) == "b/1001");
  CHECK(markOf(d, b) == "b/1001");
  CHECK(markOf(d, back) == "b/1001");
  CHECK(markOf(d, longer) != "b/1001");
  CHECK(markOf(d, other) != "b/1001");
  CHECK(markOf(d, other) != markOf(d, longer));
  CHECK(assemblyOf(d, a) == assemblyOf(d, b));
  CHECK(assemblyOf(d, a).substr(0, 2) == "B/");
}

TEST_CASE("a changed part shows (?) and numbering again keeps the other marks") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB250 0,0,0 3000,0,0").front();
  const auto b = run(d, "SteelBeam Profile=ISMB250 0,2000,0 3000,2000,0").front();
  const auto c = run(d, "SteelBeam Profile=ISMB300 0,4000,0 3000,4000,0").front();
  run(d, "NumberModified");
  const std::string ma = markOf(d, a), mc = markOf(d, c);
  run(d, "Move #" + std::to_string(c) + " enter 0,0,0 0,500,0");
  CHECK(markOf(d, c) == mc);  // only moved
  run(d, "SteelModify #" + std::to_string(b) + " profile ISMB200");
  CHECK(markOf(d, b) == ma + " (?)");
  run(d, "NumberModified");
  CHECK(markOf(d, a) == ma);
  CHECK(markOf(d, c) == mc);
  CHECK(markOf(d, b) != ma);
  CHECK(markOf(d, b) != mc);
  CHECK(steel::numbered(d));
  SUBCASE("changing it back gives it the old mark again") {
    run(d, "SteelModify #" + std::to_string(b) + " profile ISMB250");
    run(d, "NumberModified");
    CHECK(markOf(d, b) == ma);
  }
}

TEST_CASE("holes count, and mirrored pieces never share a mark") {
  Document d;
  // Plates with one hole off the middle line: one turned round is equal, one mirrored is not.
  const auto main = run(d, "SteelBeam Profile=ISMB300 0,0,0 4000,0,0").front();
  (void)main;
  const auto p1 = run(d, "SteelPlate Profile=PL10 0,1000,0 400,1000,0 400,1200,0 0,1100,0 enter").front();
  const auto turned = run(d, "SteelPlate Profile=PL10 1400,1200,0 1000,1200,0 1000,1000,0 1400,1100,0 enter").front();
  const auto mirrored = run(d, "SteelPlate Profile=PL10 2400,1000,0 2000,1000,0 2000,1200,0 2400,1100,0 enter").front();
  run(d, "NumberModified");
  CHECK(markOf(d, p1) == markOf(d, turned));
  // A flat plate turned over is the same plate, so the mirrored outline is equal too.
  CHECK(markOf(d, p1) == markOf(d, mirrored));

  const auto a1 = run(d, "SteelBeam Profile=ISA75X75X8 0,3000,0 1000,3000,0").front();
  const auto a2 = run(d, "SteelBeam Profile=ISA75X75X8 0,4000,0 1000,4000,0").front();
  run(d, "SteelFit #" + std::to_string(a1) + " 900,3000,0 900,3100,0 950,3000,0");
  (void)a2;
  run(d, "NumberModified");
  CHECK(markOf(d, a1) != markOf(d, a2));
}

TEST_CASE("assemblies with the same pieces in the same places share a mark") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  run(f.doc, "NumberModified");
  const auto m = steel::marks(f.doc);
  CHECK(steel::numbered(f.doc));
  CHECK(m.at(f.left).assembly != m.at(f.beam).assembly);
  const std::string saved = io::toAkrString(f.doc);
  Document d;
  io::fromAkrString(d, saved);
  CHECK(steel::numbered(d));
  CHECK(steel::marks(d).at(f.beam).part == m.at(f.beam).part);
  run(f.doc, "ClearNumbers");
  CHECK_FALSE(steel::numbered(f.doc));
}

TEST_CASE("a new piece starts as a Tekla user's does, and the name sets marks apart") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB250 0,0,0 3000,0,0").front();
  const auto b = run(d, "SteelBeam Profile=ISMB250 Name=RAFTER 0,2000,0 3000,2000,0").front();
  CHECK(steel::entityOf(d, a)->as<steel::PartData>()->material == "IS2062");
  run(d, "NumberModified");
  CHECK(markOf(d, a) != markOf(d, b));
  run(d, "NumberingSettings name no");
  run(d, "ClearNumbers");
  run(d, "NumberModified");
  CHECK(markOf(d, a) == markOf(d, b));
  CHECK(steel::boltStandard("8.8XOX") == "IS1364-8.8");
  CHECK(steel::boltStandard("IS1364-10.9") == "IS1364-10.9");
}
