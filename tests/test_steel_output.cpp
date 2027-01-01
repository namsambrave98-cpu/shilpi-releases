// Cutting files, lists and IFC made from the same numbers as the model.
#include "steel_helpers.hpp"

#include <akriti/bim.hpp>
#include <akriti/units.hpp>
#include <akriti/geometry.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clash.hpp>
#include <akriti/io.hpp>
#include <akriti/steel/nc.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ak;
using namespace steeltest;

namespace {
// Reads the holes and first outline back from a .nc1 file.
struct Nc {
  std::vector<std::string> header;
  struct Hole {
    char face;
    double x, y, d;
  };
  std::vector<Hole> holes;
  std::vector<std::pair<double, double>> outline;  // the first AK on the web face
};
Nc readNc(const std::string& text) {
  Nc nc;
  std::istringstream in(text);
  std::string line, block;
  bool closed = false;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.size() >= 2 && line[0] != ' ') {
      if (block == "AK" && !nc.outline.empty()) closed = true;
      block = line.substr(0, 2);
      continue;
    }
    std::istringstream row(line);
    if (block == "ST") nc.header.push_back(line.substr(2));
    if (block == "BO") {
      char face;
      std::string x;
      double y = 0, d = 0;
      row >> face >> x >> y >> d;
      nc.holes.push_back({face, std::stod(x), y, d});
    }
    if (block == "AK" && !closed) {
      char face;
      std::string x;
      double y = 0;
      row >> face >> x >> y;
      if (face == 'v') nc.outline.push_back({std::stod(x), y});
    }
  }
  return nc;
}
}  // namespace

TEST_CASE("cutting files carry the holes and notches of each mark") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  CHECK_THROWS(steel::ncFiles(f.doc));  // not numbered yet
  run(f.doc, "NumberModified");
  const auto files = steel::ncFiles(f.doc);
  CHECK(files.size() == 4);  // the drilled column, the plain one, the beam, the end plate
  const auto marks = steel::marks(f.doc);
  int seen = 0;
  for (const auto& file : files) {
    const Nc nc = readNc(file.text);
    REQUIRE(nc.header.size() >= 18);
    CHECK(file.text.find("EN\r\n") != std::string::npos);
    CHECK(nc.header[3] == file.mark);
    if (file.mark == marks.at(f.beam).part) {
      ++seen;
      CHECK(nc.header[7] == "I");
      CHECK(nc.header[6].find("ISMB250") != std::string::npos);
      // The sawn length stops at the end plate.
      CHECK(std::stod(nc.header[8]) == doctest::Approx(steel::cutLength(entity(f.doc, f.beam))).epsilon(0.001));
      REQUIRE(nc.outline.size() >= 5);
      CHECK(nc.outline.front() == nc.outline.back());
    }
    if (nc.header[7] == "B") {
      ++seen;
      CHECK(nc.holes.size() == 4);
      for (const auto& h : nc.holes) CHECK(h.d == doctest::Approx(18));  // M16 and 2 mm
    }
  }
  CHECK(seen == 2);
  const auto dxf = steel::plateDxfFiles(f.doc);
  REQUIRE(dxf.size() == 1);
  std::size_t circles = 0;
  for (std::size_t at = dxf[0].text.find("CIRCLE\n8\nHOLE"); at != std::string::npos; at = dxf[0].text.find("CIRCLE\n8\nHOLE", at + 1)) ++circles;
  CHECK(circles == 4);
}

TEST_CASE("lists add up") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  run(f.doc, "NumberModified");
  const auto parts = steel::report(f.doc, "part");
  CHECK(parts.rows.size() == 5);  // four marks and the total
  const auto bolts = steel::report(f.doc, "bolt");
  REQUIRE(bolts.rows.size() == 1);
  CHECK(bolts.rows[0][3] == "4");
  for (const auto& kind : steel::reportKinds()) {
    CAPTURE(kind);
    const auto t = steel::report(f.doc, kind);
    CHECK_FALSE(t.columns.empty());
    for (auto& r : t.rows) CHECK(r.size() == t.columns.size());
    CHECK_FALSE(t.csv().empty());
  }
}

TEST_CASE("IFC carries columns, beams, plates, bolts and assemblies") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  run(f.doc, "NumberModified");
  const auto path = (std::filesystem::temp_directory_path() / "steel_test.ifc").string();
  bim::exportIfc(f.doc, path);
  std::ifstream in(path);
  std::stringstream all;
  all << in.rdbuf();
  const std::string s = all.str();
  in.close();  // Windows takes away no file that is open
  for (const char* what : {"IFCCOLUMN(", "IFCBEAM(", "IFCPLATE(", "IFCMECHANICALFASTENER(", "IFCELEMENTASSEMBLY(", "PartMark"}) {
    CAPTURE(what);
    CHECK(s.find(what) != std::string::npos);
  }
  // A bolt group has eleven values in IFC4; with one more, readers may refuse it.
  const std::size_t at = s.find("IFCMECHANICALFASTENER(");
  const std::string bolt = s.substr(at, s.find(";\n", at) - at);
  std::size_t commas = 0;
  bool quoted = false;
  for (char ch : bolt) {
    if (ch == '\'') quoted = !quoted;
    else if (ch == ',' && !quoted) ++commas;
  }
  CHECK(commas == 10);
  std::filesystem::remove(path);
}

TEST_CASE("IFC writes a part that repeats once and places it where each stands") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  // The same bay again, 3 m along y.
  const ObjectId column = run(f.doc, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 0,3000,0 enter").front();
  const ObjectId beam = run(f.doc, "SteelBeam Profile=ISMB250 Depth=Behind 0,3000,4000 6000,3000,4000").front();
  run(f.doc, "SteelConnect 144 #" + std::to_string(column) + " #" + std::to_string(beam));
  const auto path = (std::filesystem::temp_directory_path() / "steel_maps.ifc").string();
  bim::exportIfc(f.doc, path);
  std::ifstream in(path);
  std::stringstream all;
  all << in.rdbuf();
  const std::string s = all.str();
  in.close();
  const auto times = [&](const char* what) {
    std::size_t n = 0;
    for (std::size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
  };
  // The two columns with their joints, the two end plates and the two bolt groups are alike.
  CHECK(times("IFCMAPPEDITEM(") >= 6);
  CHECK(times("IFCREPRESENTATIONMAP(") < times("IFCMAPPEDITEM("));
  std::filesystem::remove(path);
}

TEST_CASE("STEP and IGES get the steel as exact solids with its holes") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  const auto dir = std::filesystem::temp_directory_path() / "ds_steel_step";
  std::filesystem::create_directories(dir);
  for (const char* ending : {"step", "igs"}) {
    CAPTURE(ending);
    const std::string path = (dir / (std::string("frame.") + ending)).string();
    io::exportFile(f.doc, path);
    Document back;
    io::importFile(back, path);
    std::size_t solids = 0, round = 0;
    for (ObjectId id : back.objectIds()) {
      for (TopExp_Explorer s(back.get(id)->shape, TopAbs_SOLID); s.More(); s.Next()) ++solids;
      for (TopExp_Explorer x(back.get(id)->shape, TopAbs_FACE); x.More(); x.Next())
        if (BRepAdaptor_Surface(TopoDS::Face(x.Current())).GetType() == GeomAbs_Cylinder) ++round;
    }
    CHECK(round > 8);  // bolt holes and shanks, true circles
    if (std::string(ending) == "step") CHECK(solids >= 4);  // two columns, the beam, the end plate, bolts
  }
  std::filesystem::remove_all(dir);
}

TEST_CASE("Clash on steel: crossing members clash, connected ones only touch") {
  Frame f;
  auto all = f.doc.objectIds();
  // As drawn, each end of the beam runs into the middle of its column.
  CHECK(clashes(f.doc, all, all, 0).list.size() == 2);
  for (ObjectId column : {f.left, f.right}) run(f.doc, "SteelConnect 144 #" + std::to_string(column) + " #" + std::to_string(f.beam));
  all = f.doc.objectIds();
  const Clashes joined = clashes(f.doc, all, all, 0);
  CHECK(joined.list.empty());  // the beam is cut back to its end plates
  CHECK(joined.touching >= 4);
  // A beam run straight through the first.
  const ObjectId through = run(f.doc, "SteelBeam Profile=ISMB250 Depth=Behind 3000,-1000,4000 3000,1000,4000").front();
  all = f.doc.objectIds();
  const Clashes crossed = clashes(f.doc, all, all, 0);
  REQUIRE(crossed.list.size() == 1);
  CHECK(std::minmax(crossed.list[0].a, crossed.list[0].b) == std::minmax(f.beam, through));
  CHECK(crossed.list[0].at.x == doctest::Approx(3000).epsilon(0.05));
  // With a clearance, what only rests against each other is too near.
  CHECK_FALSE(clashes(f.doc, {f.beam}, all, 5).list.empty());
}

TEST_CASE("STEP and Clash go by the size on screen when the document is in another unit") {
  for (const LengthUnit unit : {LengthUnit::Inch, LengthUnit::Metre}) {
    CAPTURE(unitName(unit));
    Document d;
    d.begin("Units");
    d.setUnits(unit);
    d.commit();
    run(d, "SteelColumn Profile=ISMB300 Top=180 Bottom=0 0,0,0 enter");
    const auto box = run(d, "Box 2000,0,0 2010,10,0 10");
    REQUIRE(box.size() == 1);
    const ObjectId column = d.objectIds().front();
    CHECK(clashes(d, {column}, box, 0).list.empty());
    const BBox shown = geom::boundingBox(d.get(column)->shape);
    const auto path = (std::filesystem::temp_directory_path() / "steel_units.step").string();
    io::exportFile(d, path);
    Document back;
    io::importFile(back, path);
    BBox all;
    for (ObjectId id : back.objectIds()) all.add(geom::boundingBox(back.get(id)->shape));
    // The file is read into millimetres; the column is as tall there as it was shown.
    CHECK(all.max.z == doctest::Approx(shown.max.z * unitToMm(unit)).epsilon(0.001));
    std::filesystem::remove(path);
  }
}

TEST_CASE("steel in a block keeps its holes and bolts in STEP") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  const auto path = (std::filesystem::temp_directory_path() / "steel_block.step").string();
  const auto solids = [&](const Document& of) {
    io::exportFile(of, path);
    Document back;
    io::importFile(back, path);
    std::size_t n = 0;
    for (ObjectId id : back.objectIds())
      for (TopExp_Explorer s(back.get(id)->shape, TopAbs_SOLID); s.More(); s.Next()) ++n;
    return n;
  };
  const std::size_t loose = solids(f.doc);
  std::vector<Object> members;
  for (ObjectId id : f.doc.objectIds()) members.push_back(*f.doc.get(id));
  Document with;
  const int block = blocks::define(with, "Frame", members, Plane{});
  with.begin("Use");
  with.add(blocks::use(with, block, blocks::Matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}));
  with.commit();
  CHECK(solids(with) == loose);
  std::filesystem::remove(path);
}
