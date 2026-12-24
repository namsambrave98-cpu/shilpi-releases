#include "sketch_screen.hpp"

#include <cstdlib>
#include <system_error>

#if !defined(_WIN32)
namespace ak::app {

struct SketchScreen::Web {};

SketchScreen::SketchScreen(void*, std::filesystem::path page, std::filesystem::path data) : page_(std::move(page)), data_(std::move(data)) {
  trouble_ = "Sketch opens inside the window on Windows. Here it opens in the web browser.";
}
SketchScreen::~SketchScreen() = default;
void SketchScreen::show(int, int, int, int) {}
void SketchScreen::hide() {}
void SketchScreen::finish() {}
void SketchScreen::send(const std::string&, const std::vector<std::uint8_t>&) {}
bool SketchScreen::inWindow() const { return false; }

bool SketchScreen::openOutside() const {
  std::error_code ec;
  const auto index = page_ / "index.html";
  if (!std::filesystem::exists(index, ec)) return false;
  std::string quoted = "'";
  for (char c : index.string()) quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
  quoted += "'";
#if defined(__APPLE__)
  const std::string cmd = "open " + quoted + " &";
#else
  const std::string cmd = "xdg-open " + quoted + " >/dev/null 2>&1 &";
#endif
  return std::system(cmd.c_str()) == 0;
}

}  // namespace ak::app
#endif
