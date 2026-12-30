#include <akriti/ai/revit.hpp>
#include <akriti/link/lapin.hpp>

#include <doctest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
std::string utf8(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}

void home(const char* value) {
#if defined(_WIN32)
  _putenv_s("AKRITI_HOME", value ? value : "");
#else
  value ? setenv("AKRITI_HOME", value, 1) : unsetenv("AKRITI_HOME");
#endif
}

// A settings folder and a Revit content folder of their own, removed at the end.
struct Made {
  fs::path root = fs::temp_directory_path() / ("revit-libraries-" + std::to_string(std::random_device{}()));
  std::optional<std::string> was;
  Made() {
    if (const char* h = std::getenv("AKRITI_HOME")) was = h;
    home(utf8(root / "settings").c_str());
    file("Autodesk/RVT 2021/Libraries/India/Plumbing/MEP/Fixtures/Water Closets/M_Flush Tank.rfa");
    file("Autodesk/RVT 2021/Libraries/India/Doors/M_Single.rfa");
    file("Autodesk/RVT 2021/Templates/India/Default.rte");
    file("Autodesk/RVT 2019/Libraries/India/Doors/Old.rfa");
    fs::create_directories(root / "Autodesk" / "RVT 2024");
  }
  ~Made() {
    home(was ? was->c_str() : nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  void file(const char* path) {
    fs::create_directories((root / path).parent_path());
    std::ofstream(root / path) << "not a Revit file";
  }
};
}  // namespace

TEST_CASE("Revit libraries: a folder is kept once, found where Revit puts it, and taken off") {
  Made made;
  CHECK(ak::ai::revitLibraries().empty());
  const std::string in = utf8(made.root / "Autodesk"), full = utf8(made.root / "Autodesk" / "RVT 2021");
  // Before 2020 the files cannot be read, and RVT 2024 has no library in it.
  CHECK(ak::ai::foundRevitLibraries(in) == std::vector<std::string>{full});
  CHECK(ak::ai::addRevitLibrary(full + "/") == "");
  CHECK(ak::ai::addRevitLibrary(full) == "");
  CHECK(ak::ai::revitLibraries() == std::vector<std::string>{full});
  CHECK(ak::ai::foundRevitLibraries(in).empty());
  CHECK(ak::ai::addRevitLibrary(full + "/none") != "");
  CHECK(ak::ai::addRevitLibrary("") != "");
  CHECK(ak::ai::removeRevitLibrary(in) != "");
  CHECK(ak::ai::removeRevitLibrary(full) == "");
  CHECK(ak::ai::revitLibraries().empty());
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("Revit libraries: a real engine lists their families by kind" *
          doctest::skip(std::getenv("LAPIN_PORT") == nullptr || std::getenv("SHILPI_LAPIN_PATCHED") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  Made made;
  REQUIRE(ak::ai::addRevitLibrary(utf8(made.root / "Autodesk" / "RVT 2021")) == "");
  const std::string said = ak::ai::tellRevitLibraries(*engine);
  CHECK(said.find("2 families, 1 template") != std::string::npos);
  const json r = json::parse(engine->call("doc.query", json{{"name", "revitfamily.library"}, {"args", {{"search", "water"}}}}.dump()));
  REQUIRE(r["families"].size() == 1);
  CHECK(r["families"][0]["group"] == "Plumbing (India)");
  CHECK(r["families"][0]["about"] == "MEP · Fixtures · Water Closets");
  // What is no Revit file is refused, and leaves the engine as it was.
  CHECK_THROWS(ak::ai::importRevit(*engine, r["families"][0]["path"].get<std::string>()));
  REQUIRE(ak::ai::removeRevitLibrary(utf8(made.root / "Autodesk" / "RVT 2021")) == "");
  CHECK(ak::ai::tellRevitLibraries(*engine) == "No Revit library is added");
}
