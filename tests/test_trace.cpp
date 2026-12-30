// The start log: one that tells of a fault is kept when later starts push the others out.
#include <doctest.h>

#include <akriti/trace.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace ak;
namespace fs = std::filesystem;

namespace {
struct Folder {
  fs::path at = fs::temp_directory_path() / ("akriti-trace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  Folder() { fs::create_directories(at); }
  ~Folder() {
    std::error_code none;
    fs::remove_all(at, none);
  }
  fs::path write(const std::string& text) const {
    const fs::path p = at / "startup-log-1.txt";
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    return p;
  }
  std::size_t kept() const {
    std::size_t n = 0;
    for (const auto& f : fs::directory_iterator(at)) n += f.path().filename().string().rfind("crash-log-", 0) == 0;
    return n;
  }
};
}  // namespace

TEST_CASE("trace: the log of a run that did not close is kept, one that closed is not") {
  Folder f;
  const std::string begun = "    0.001 s  0.6.2\n    1.250 s  frame 1 is on the screen, 1920 x 1080\n";
  trace::keepUnfinished(f.write(begun + "   12.500 s  closed\n"));
  trace::keepUnfinished(f.write(begun + "   12.500 s  closed\r\n"));
  trace::keepUnfinished(f.write(begun + "   12.500 s  closed by force stop\n"));
  trace::keepUnfinished(f.write(""));
  trace::keepUnfinished(f.at / "not-there.txt");
  CHECK(f.kept() == 0);
  const std::string bad = begun + "   12.500 s  fault: exception 0xc0000005\n";
  trace::keepUnfinished(f.write(bad));
  REQUIRE(f.kept() == 1);
  for (const auto& e : fs::directory_iterator(f.at)) {
    if (e.path().filename().string().rfind("crash-log-", 0) != 0) continue;
    std::ifstream in(e.path(), std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == bad);
  }
}

TEST_CASE("trace: only the newest twenty such logs stay") {
  Folder f;
  for (int i = 0; i < 25; ++i) {
    const fs::path p = f.write("    0.001 s  0.6.2\n    1.000 s  run " + std::to_string(i) + "\n");
    fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(100 - i));
    trace::keepUnfinished(p);
  }
  CHECK(f.kept() == 20);
  bool first = false, last = false;
  for (const auto& e : fs::directory_iterator(f.at)) {
    std::ifstream in(e.path(), std::ios::binary);
    const std::string all(std::istreambuf_iterator<char>(in), {});
    if (e.path().filename() == "startup-log-1.txt") continue;
    first = first || all.find("run 4\n") != std::string::npos;
    last = last || all.find("run 24\n") != std::string::npos;
  }
  CHECK_FALSE(first);
  CHECK(last);
}
