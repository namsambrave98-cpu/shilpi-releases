// The Grasshopper window: a definition's inputs and results, run by the Rhino on this computer.
#pragma once

#include <akriti/document.hpp>
#include <akriti/link/grasshopper.hpp>

#include <functional>
#include <string>

namespace ak::app {

class GrasshopperPanel {
 public:
  using Print = std::function<void(const std::string&)>;
  GrasshopperPanel(Document& doc, Print print);

  // Every frame: takes in results, and draws the window when it is open.
  void frame(float scale);
  // Grasshopper, GrasshopperOpen, GrasshopperUse, GrasshopperSet, GrasshopperInput, GrasshopperBake,
  // GrasshopperOff. True when the line was one of them.
  bool command(const std::string& line);
  void show(bool on = true);
  bool shown() const { return open_; }
  // The app opened another model or started a new one.
  void documentReplaced();

 private:
  void window(float scale);
  void waiting(float scale);
  void choose(float scale);
  void inputs(float scale);
  void inputRow(link::GhInput& in, float scale);
  void results(float scale);
  void openDialog();
  void useSelection(link::GhInput& in);
  void bake();

  Document& doc_;
  Print print_;
  link::GrasshopperLink link_;
  bool open_ = false;
  std::string toPlay_;     // waits until Grasshopper is there
  bool playing_ = false;   // GrasshopperPlayer: keep the result and let go as soon as it is there
  std::string say_;        // the last thing worth telling, shown at the bottom
  std::string lastError_;
};

}  // namespace ak::app
