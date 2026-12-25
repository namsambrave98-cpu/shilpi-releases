// Getting the BIM add-on (Lapin, built by lapin-addon/) onto this PC: downloaded from Shilpi's
// releases and checked against its SHA-256, or taken from a zip file the person has. Windows only.
#pragma once

#include <memory>
#include <string>

namespace ak::app {

class BimAddon {
 public:
  BimAddon();
  ~BimAddon();
  // The offer, on Shilpi's own BIM screen while there is no add-on. True once one has just been put in.
  bool draw();
  void offer() { shown_ = true; }

 private:
  struct Job;
  std::unique_ptr<Job> job_;
  bool shown_ = true;
};

}  // namespace ak::app
