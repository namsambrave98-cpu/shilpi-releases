// The BIM screen as Lapin itself (lapinbim.com, MIT): the installed Lapin, unchanged, with its
// window shown inside Shilpi's under the screen tabs. Windows only; elsewhere, and where Lapin is
// not installed, the BIM screen stays Shilpi's own.
#pragma once

#include <memory>
#include <string>

namespace ak::app {

class LapinScreen {
 public:
  explicit LapinScreen(void* window);  // Shilpi's HWND
  ~LapinScreen();
  bool installed() const;              // a Lapin to show was found
  void show(int x, int y, int w, int h);  // every frame it is on screen, in client pixels
  void hide();
  bool running() const;                // its window is inside ours
  void finish();                       // on leaving Shilpi: Lapin gets its window back and closes itself
  const std::string& trouble() const { return trouble_; }

 private:
  struct Side;
  std::unique_ptr<Side> side_;
  std::string trouble_;
};

}  // namespace ak::app
