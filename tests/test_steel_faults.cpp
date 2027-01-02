// Faults found by working in the Structural screen as a detailer does, each as it was met.
#include "steel_helpers.hpp"

#include <akriti/steel/commands.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/numbering.hpp>

#include <algorithm>
#include <filesystem>

using namespace steeltest;

namespace {
ObjectId connect(Document& d, int number, ObjectId main, ObjectId secondary) {
  return run(d, "SteelConnect " + std::to_string(number) + " #" + std::to_string(main) + " #" + std::to_string(secondary)).front();
}
bool inputOf(const Document& d, ObjectId j, ObjectId part) {
  const auto& in = joint(d, j).inputs;
  return std::find(in.begin(), in.end(), part) != in.end();
}
std::string valueOf(const Document& d, ObjectId id, const std::string& key) {
  for (const auto& [k, v] : steel::properties(entity(d, id)))
    if (k == key) return v;
  return "?";
}
std::string id(ObjectId o) { return "#" + std::to_string(o); }
}  // namespace

TEST_CASE("steel: settings given to one component do not reach the next one made") {
  Frame f;
  std::string said;
  CommandSession s(f.doc, [&](const std::string& m) { said = m; });   // as on screen: options are remembered
  s.start("SteelConnect Set=type:flush 144 " + id(f.left) + " " + id(f.beam));
  REQUIRE(s.status() == CommandSession::Status::Done);
  s.start("SteelConnect 146 " + id(f.right) + " " + id(f.beam));
  CAPTURE(said);
  CHECK(s.status() == CommandSession::Status::Done);   // 146 has no "type": it used to fail on it
  CHECK(joint(f.doc, s.lastCreated().front()).values.empty());
}

TEST_CASE("steel: a grid changed in the pane has a label on every line") {
  Document d;
  const ObjectId g = run(d, "SteelGrid \"X=0 2*6000\" \"Y=0 5000\" \"Z=0 4000\" 0,0,0").front();
  run(d, "SteelModify " + id(g) + " enter x \"0 4*6000\"");
  run(d, "SteelModify " + id(g) + " enter y \"0 3*5000\"");
  run(d, "SteelModify " + id(g) + " enter z \"0 5000\"");
  const auto& grid = *entity(d, g).as<steel::GridData>();
  CHECK(grid.xNames == std::vector<std::string>{"1", "2", "3", "4", "5"});
  CHECK(grid.yNames == std::vector<std::string>{"A", "B", "C", "D"});
  CHECK(grid.zNames == std::vector<std::string>{"0", "+5000"});
  run(d, "SteelModify " + id(g) + " enter labelsX \"P Q\"");
  CHECK(valueOf(d, g, "labelsX") == "P Q R S T");
}

TEST_CASE("steel: splitting a member leaves each connection at its own end") {
  Frame f;
  const ObjectId a = connect(f.doc, 144, f.left, f.beam), b = connect(f.doc, 144, f.right, f.beam);
  const ObjectId far = run(f.doc, "SteelSplit " + id(f.beam) + " 3000,0,4000").front();
  CHECK(inputOf(f.doc, a, f.beam));
  CHECK(inputOf(f.doc, b, far));
  CHECK_FALSE(inputOf(f.doc, b, f.beam));
  CHECK(joint(f.doc, a).state == steel::JointData::Ok);
  CHECK(joint(f.doc, b).state == steel::JointData::Ok);
  for (const auto& k : part(f.doc, f.beam).cuts) CHECK(k.owner == a);
  for (const auto& k : part(f.doc, far).cuts) CHECK(k.owner == b);
  // Put together again it has both, and no splice is left between what is one piece.
  const ObjectId splice = connect(f.doc, 77, f.beam, far);
  run(f.doc, "SteelCombine " + id(f.beam) + " " + id(far) + " enter");
  CHECK_FALSE(f.doc.get(far));
  CHECK_FALSE(f.doc.get(splice));
  REQUIRE(f.doc.get(a));
  REQUIRE(f.doc.get(b));
  CHECK(inputOf(f.doc, b, f.beam));
  CHECK((part(f.doc, f.beam).points[1] - part(f.doc, f.beam).points[0]).length() == doctest::Approx(6000));
}

TEST_CASE("steel: only equal members are combined") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB300 0,0,0 3000,0,0").front(), b = run(d, "SteelBeam Profile=ISMB200 3000,0,0 6000,0,0").front();
  CHECK_THROWS(run(d, "SteelCombine " + id(a) + " " + id(b) + " enter"));
  CHECK(d.get(b));
}

TEST_CASE("steel: another start number or prefix asks for new numbers, and gives them") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB300 0,0,0 3000,0,0").front();
  run(d, "SteelBeam Profile=ISMB200 0,1000,0 3000,1000,0");
  run(d, "NumberModified");
  REQUIRE(steel::numbered(d));
  const std::string before = steel::marks(d).at(a).shownPart();
  run(d, "SteelModify " + id(a) + " enter partStart 2001");
  CHECK_FALSE(steel::marks(d).at(a).partCurrent);
  run(d, "NumberModified");
  CHECK(steel::marks(d).at(a).partCurrent);
  CHECK(steel::marks(d).at(a).shownPart() == "b/2001");
  CHECK(before != "b/2001");
  run(d, "SteelModify " + id(a) + " enter partPrefix RB");
  CHECK_FALSE(steel::marks(d).at(a).partCurrent);
  run(d, "NumberModified");
  CHECK(steel::marks(d).at(a).shownPart() == "RB/2001");
  // Numbering again changes nothing.
  CHECK(steel::number(d, {}, true).changes.empty());
}

TEST_CASE("steel: with Welds ticked a weld of another size makes another assembly") {
  Document d;
  std::vector<ObjectId> beams, welds;
  for (const char* y : {"0", "2000"}) {
    const std::string at = y;
    beams.push_back(run(d, "SteelBeam Profile=ISMB300 Depth=Middle 0," + at + ",0 3000," + at + ",0").front());
    const auto p = run(d, "SteelPlate 1000," + at + ",200 1100," + at + ",200 1100," + at + ",300 1000," + at + ",300 enter").front();
    welds.push_back(run(d, "SteelWeld " + id(beams.back()) + " " + id(p) + " enter").front());
  }
  run(d, "SteelModify " + id(welds[1]) + " enter above 10");
  run(d, "NumberModified");
  CHECK(steel::marks(d).at(beams[0]).assembly == steel::marks(d).at(beams[1]).assembly);
  run(d, "NumberingSettings welds yes");
  CHECK_FALSE(steel::numbered(d));
  run(d, "NumberModified");
  CHECK(steel::marks(d).at(beams[0]).assembly != steel::marks(d).at(beams[1]).assembly);
  CHECK(steel::numbered(d));
}

TEST_CASE("steel: words where a component wants a number are told, not passed over") {
  Frame f;
  const ObjectId j = connect(f.doc, 144, f.left, f.beam);
  run(f.doc, "SteelJointSettings \"Set=tp:PL12\" " + id(j) + " enter");
  CHECK(joint(f.doc, j).state == steel::JointData::Problem);
  REQUIRE(joint(f.doc, j).notes.size() == 1);
  CHECK(joint(f.doc, j).notes[0].find("'PL12' is not a number") != std::string::npos);
  run(f.doc, "SteelJointSettings Set=tp:12 " + id(j) + " enter");
  CHECK(joint(f.doc, j).state == steel::JointData::Ok);
}

TEST_CASE("steel: a drawing that changes after it was issued is no longer issued") {
  Document d;
  const auto a = run(d, "SteelBeam Profile=ISMB300 0,0,0 3000,0,0").front();
  run(d, "NumberModified");
  run(d, "SteelCreateDrawings W");
  run(d, "SteelIssueDrawings all A");
  run(d, "SteelCreateDrawings W");
  CHECK(steel::project(d).drawings.at(0).issued);   // nothing has changed
  run(d, "SteelModify " + id(a) + " enter end 3500,0,0");
  run(d, "NumberModified");
  run(d, "SteelCreateDrawings W");
  REQUIRE(steel::project(d).drawings.size() == 1);
  CHECK_FALSE(steel::project(d).drawings[0].issued);
  CHECK(steel::project(d).drawings[0].revision == "A");
}

TEST_CASE("steel: the type of a weld is a name, and a number still says it") {
  Frame f;
  const ObjectId w = run(f.doc, "SteelWeld Type=3 " + id(f.left) + " " + id(f.beam) + " enter").front();
  CHECK(valueOf(f.doc, w, "type") == "V butt");
  run(f.doc, "SteelModify " + id(w) + " enter type fillet");
  CHECK(entity(f.doc, w).as<steel::WeldData>()->above.type == 10);
}

TEST_CASE("steel: files named without a folder go where the program says, with the whole path told") {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "steel_output_folder";
  fs::remove_all(dir);
  fs::create_directories(dir);
  steel::setOutputFolder(dir.generic_string());
  Document d;
  run(d, "SteelBeam Profile=ISMB300 0,0,0 3000,0,0");
  run(d, "NumberModified");
  std::string said;
  CommandSession::runLine(d, "ExportNC NC_Files", Plane::worldXY(), [&](const std::string& m) { said = m; });
  steel::setOutputFolder("");
  CHECK(fs::exists(dir / "NC_Files" / "b1001.nc1"));
  CHECK(said.find(dir.generic_string()) != std::string::npos);
  fs::remove_all(dir);
}

TEST_CASE("steel: a beam drawn in an elevation stands as one drawn in plan") {
  Document d;
  const auto plan = run(d, "SteelBeam Profile=ISMB300 0,0,4000 6000,0,4000").front();
  const auto front = CommandSession::runLine(d, "SteelBeam Profile=ISMB300 w0,0,4000 w6000,0,4000", Plane::worldXZ()).front();
  const auto a = steel::memberFrame(part(d, plan)), b = steel::memberFrame(part(d, front));
  CHECK((a.y - b.y).length() < 1e-9);
  CHECK((a.origin - b.origin).length() < 1e-6);
}

TEST_CASE("steel: the weld of two lapped plates runs at an edge, where it is seen") {
  Document d;
  const auto a = run(d, "SteelPlate 0,0,0 400,0,0 400,300,0 0,300,0 enter").front();
  const auto b = run(d, "SteelPlate 200,0,10 600,0,10 600,300,10 200,300,10 enter").front();
  const auto w = run(d, "SteelWeld " + id(a) + " " + id(b) + " enter").front();
  const auto& path = entity(d, w).as<steel::WeldData>()->path;
  REQUIRE(path.size() == 1);
  CHECK(path[0].first.x == doctest::Approx(200));
  CHECK((path[0].second - path[0].first).length() == doctest::Approx(300));
}
