// BIM (Lapin, built by lapin-addon/) comes inside the setup, with a box to leave it out. The BIM
// library (library/) is got here: downloaded from Design Studio's releases and checked against its SHA-256,
// or taken from a zip file the person has. Windows only.
#pragma once

#include <memory>
#include <string>
#include <utility>

namespace ak::app {

struct PackageJob;

class BimAddon {
 public:
  // How to get BIM, on Design Studio's own BIM screen while it is not installed.
  void draw();
  void offer() { shown_ = true; }

 private:
  bool shown_ = true;
};

// The optional library of ready-made types and models: a download of its own, removable on its own.
class BimLibrary {
 public:
  BimLibrary();
  ~BimLibrary();
  void draw();  // its window, while shown
  void offer() { shown_ = true; }
  bool shown() const { return shown_; }
  bool revitChanged() { return std::exchange(revitChanged_, false); }  // a Revit library was added or taken off in the window
  std::string folder() const;  // where it is installed (UTF-8), empty when it is not

 private:
  std::unique_ptr<PackageJob> job_;
  bool shown_ = false, revitChanged_ = false;
};

}  // namespace ak::app
