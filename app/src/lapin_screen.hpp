// The BIM screen as Lapin itself (lapinbim.com, MIT): the BIM add-on (or an installed Lapin), with
// its window shown inside Design Studio's under the screen tabs. Windows only; elsewhere, and where neither
// is installed, the BIM screen stays Design Studio's own.
#pragma once

#include <memory>
#include <string>

namespace ak::app {

class LapinScreen {
 public:
  explicit LapinScreen(void* window);  // Design Studio's HWND
  ~LapinScreen();
  bool installed() const;              // a Lapin to show was found
  void look();                         // again, after installing the add-on
  int enginePort() const;              // the port of its engine, 0 until it is up
  void show(int x, int y, int w, int h);  // every frame it is on screen, in client pixels
  void hide();
  void takeKeys();                     // the keyboard back from its window, for Design Studio's own boxes
  void giveKeys();                     // and to it again
  bool running() const;                // its window is inside ours
  void finish();                       // on leaving Design Studio: Lapin gets its window back and closes itself
  const std::string& trouble() const { return trouble_; }

 private:
  struct Side;
  std::unique_ptr<Side> side_;
  std::string trouble_;
};

}  // namespace ak::app
