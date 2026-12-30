#include "sketch_screen.hpp"

#include <akriti/ai/child.hpp>

#include <cstdlib>
#include <system_error>

#if !defined(_WIN32)
namespace ak::app {

// Outside Windows the page runs in the web browser, which cannot be asked. For tests, AKRITI_SKETCH_PROGRAM names
// a program that holds the page and answers a line for a line (tests/sketch_page.mjs).
struct SketchScreen::Web {
  std::unique_ptr<proc::Child> child;
  int asked = 0;
};

SketchScreen::SketchScreen(void*, std::filesystem::path page, std::filesystem::path data) : page_(std::move(page)), data_(std::move(data)) {
  trouble_ = "Sketch opens inside the window on Windows. Here it opens in the web browser.";
}
SketchScreen::~SketchScreen() = default;
void SketchScreen::show(int, int, int, int) {}
void SketchScreen::hide() {}
void SketchScreen::finish() {}
void SketchScreen::send(const std::string&, const std::vector<std::uint8_t>&) {}
bool SketchScreen::inWindow() const { return false; }

bool SketchScreen::ask(const std::string& op, const std::string& argsJson, std::string& answer) {
  const char* program = std::getenv("AKRITI_SKETCH_PROGRAM");
  if (!program || !*program) return answer = "on this computer the page runs in the web browser, where AI cannot reach it; it can on Windows", false;
  if (!web_) web_ = std::make_unique<Web>();
  std::string why;
  if (!web_->child) web_->child = proc::Child::start(program, {page_.string()}, why);
  if (!web_->child) return answer = why, false;
  const std::string head = "{\"type\":\"ai\",\"id\":" + std::to_string(++web_->asked) + ",\"op\":\"" + op + "\",\"args\":" + argsJson + "}";
  if (web_->child->send(head) && web_->child->receive(answer)) return true;
  web_->child.reset();
  return answer = "the page stopped", false;
}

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
