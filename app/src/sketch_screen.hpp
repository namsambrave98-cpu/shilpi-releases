// The Sketch workspace: the sketching page in share/design-studio/sketch, shown inside the window
// under the screen tabs. On Windows it runs in the system's web view (WebView2), which gives
// the pen its pressure and tilt; elsewhere it opens in the web browser.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ak::app {

class SketchScreen {
 public:
  // `window` is the program's HWND on Windows and unused elsewhere. `page` is the folder that
  // holds index.html, `data` where the web view keeps the sketches.
  SketchScreen(void* window, std::filesystem::path page, std::filesystem::path data);
  ~SketchScreen();
  void show(int x, int y, int w, int h);  // every frame it is on screen, in client pixels
  void hide();
  void finish();                           // on leaving the program: lets the page keep the last strokes
  // A picture of a view, to draw over. Kept until the page is ready for it.
  void send(const std::string& name, const std::vector<std::uint8_t>& png);
  // A question of an AI's to the page (app/sketch/js/ai.js), which starts it when it is not up yet. Waits for the
  // answer, a JSON object; false when there is none, and `answer` says why. Not from inside a call of the web view.
  bool ask(const std::string& op, const std::string& argsJson, std::string& answer);
  bool inWindow() const;                  // false: this computer cannot show it in the window
  const std::string& trouble() const { return trouble_; }
  const std::filesystem::path& page() const { return page_; }
  bool openOutside() const;               // the same page in the web browser
  struct Web;                             // the Windows side

 private:
  std::filesystem::path page_, data_;
  std::string trouble_;
  std::unique_ptr<Web> web_;
  void* window_ = nullptr;
};

}  // namespace ak::app
