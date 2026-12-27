// Getting the BIM add-on (Lapin, built by lapin-addon/) and the BIM library (library/) onto this PC:
// downloaded from Shilpi's releases and checked against its SHA-256, or taken from a zip file the
// person has. Windows only.
#pragma once

#include <memory>
#include <string>

namespace ak::app {

struct PackageJob;

class BimAddon {
 public:
  BimAddon();
  ~BimAddon();
  // The offer, on Shilpi's own BIM screen while there is no add-on. True once one has just been put in.
  bool draw();
  void offer() { shown_ = true; }

 private:
  std::unique_ptr<PackageJob> job_;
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

 private:
  std::unique_ptr<PackageJob> job_;
  bool shown_ = false;
};

}  // namespace ak::app
