// Cutting files, lists and IFC made from the same numbers as the model.
#include "steel_helpers.hpp"

#include <akriti/bim.hpp>
#include <akriti/steel/nc.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>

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
  std::filesystem::remove(path);
}
