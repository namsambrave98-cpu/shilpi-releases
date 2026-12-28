// The one print list: PDFs from 2D, 3D and BIM joined into one.
#include <doctest.h>

#include <akriti/document.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/layouts.hpp>
#include <akriti/link/bim_sheets.hpp>
#include <akriti/pdf_join.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

constexpr double kPt = 72.0 / 25.4;   // points in a mm

std::string flatSheet(double width, double height) {
  ak::draft::MemDb db;
  ak::draft::PlotJob job;
  job.width = width, job.height = height;
  return ak::draft::plotPdf(db, job);
}

std::string layoutSheet(double width, double height) {
  ak::Document doc;
  ak::layouts::Page page;
  page.name = "Layout", page.width = width, page.height = height;
  return ak::layouts::pdf(doc, {page});
}

// A PDF put together by hand, laid out unlike Design Studio's own: the size on the page tree, the length
// of a stream in an object of its own, a layer, and a line 1.5 wide.
std::string otherPdf() {
  const std::string lines = "1.5 w 0 0 m 100 100 l S";
  const std::vector<std::string> body = {
      "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [6 0 R] /D << /ON [6 0 R] >> >> >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 1000 500] >>",
      "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Resources << /Properties << /L1 6 0 R >> >> >>",
      "<< /Length 5 0 R >>\nstream\n" + lines + "\nendstream",
      std::to_string(lines.size()),
      "<< /Type /OCG /Name (Walls \\(outer\\)) >>"};
  std::string o = "%PDF-1.6\n";
  std::vector<std::size_t> at;
  for (std::size_t i = 0; i < body.size(); ++i) {
    at.push_back(o.size());
    o += std::to_string(i + 1) + " 0 obj\n" + body[i] + "\nendobj\n";
  }
  const std::size_t xref = o.size();
  o += "xref\n0 " + std::to_string(body.size() + 1) + "\n0000000000 65535 f \n";
  for (auto a : at) {
    const std::string n = std::to_string(a);
    o += std::string(10 - n.size(), '0') + n + " 00000 n \n";
  }
  return o + "trailer\n<< /Size " + std::to_string(body.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
}

void sized(const ak::pdf::Size& s, double width, double height) {
  CHECK(s.width == doctest::Approx(width).epsilon(0.001));
  CHECK(s.height == doctest::Approx(height).epsilon(0.001));
}

}  // namespace

TEST_CASE("one PDF from a 2D sheet, a 3D layout and another program's sheet") {
  const auto joined = ak::pdf::join({{flatSheet(420, 297), "2D"}, {layoutSheet(594, 420), "3D"}, {otherPdf(), "BIM"}});
  const auto sizes = ak::pdf::pageSizes(joined);
  REQUIRE(sizes.size() == 3);
  sized(sizes[0], 420 * kPt, 297 * kPt);
  sized(sizes[1], 594 * kPt, 420 * kPt);
  sized(sizes[2], 1000, 500);
  CHECK(joined.find("1.5 w 0 0 m 100 100 l S") != std::string::npos);
  CHECK(joined.find("(Walls \\(outer\\))") != std::string::npos);
  CHECK(joined.find("/OCProperties") != std::string::npos);
  CHECK(joined.find("/Outlines") != std::string::npos);
  // What comes out can be read and joined again.
  CHECK(ak::pdf::pageSizes(ak::pdf::join({{joined, ""}, {flatSheet(210, 297), "again"}})).size() == 4);
}

TEST_CASE("the print list's order is the PDF's order") {
  const auto sizes = ak::pdf::pageSizes(ak::pdf::join({{otherPdf(), "a"}, {flatSheet(297, 210), "b"}}));
  REQUIRE(sizes.size() == 2);
  sized(sizes[0], 1000, 500);
  sized(sizes[1], 297 * kPt, 210 * kPt);
}

TEST_CASE("what is not a readable PDF is refused by name") {
  CHECK_THROWS_WITH(ak::pdf::join({{"hello", "Plan"}}), "Plan: it is not a PDF");
  const std::string whole = flatSheet(297, 210);
  CHECK_THROWS(ak::pdf::join({{whole.substr(0, whole.size() / 2), "half"}}));
  CHECK_THROWS(ak::pdf::join({}));
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("BIM sheets from a real engine join with a 2D sheet" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  engine->fresh();
  CHECK(ak::link::bimSheets(*engine).empty());
  engine->call("doc.execute", R"({"command":"sheet.create","args":{"number":"A-10","name":"Second","paper":"A2","orientation":"portrait"}})");
  engine->call("doc.execute", R"({"command":"sheet.create","args":{"number":"A-2","name":"First","paper":"A3","orientation":"landscape"}})");
  const auto sheets = ak::link::bimSheets(*engine);
  REQUIRE(sheets.size() == 2);
  CHECK(sheets[0].name == "First");
  CHECK(sheets[1].paper == "A2 portrait");

  const std::string folder = (std::filesystem::temp_directory_path() / "design-studio-bim-sheets-test").string();
  std::vector<ak::pdf::Part> parts = {{flatSheet(297, 210), "2D"}};
  for (auto& s : sheets) parts.push_back({ak::link::bimSheetPdf(*engine, s.id, folder, ak::link::BimColour::Greys), s.name});
  const auto sizes = ak::pdf::pageSizes(ak::pdf::join(parts));
  REQUIRE(sizes.size() == 3);
  sized(sizes[1], 420 * kPt, 297 * kPt);
  sized(sizes[2], 420 * kPt, 594 * kPt);
  engine->fresh();
}
