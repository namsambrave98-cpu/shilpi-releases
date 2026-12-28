// "A newer Design Studio is ready": the check for updates and its small window, shared by
// the drafting and modelling screens. Nothing is installed without a click.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace ak::app {

class Updates {
 public:
  Updates();
  void checkAtStart();  // at most once a day, and only if the box is ticked
  void open();          // from the menu: show the window and look now
  // `restart` asks about unsaved work and, if nothing is called off, calls arm() and closes.
  void draw(const std::function<void()>& restart);
  void arm() { armed_ = true; }
  void launchIfArmed();  // once the window is gone

 private:
  struct Job;
  void look();
  void fetch();
  void save() const;
  std::shared_ptr<Job> job_;
  std::string url_;
  bool show_ = false, manual_ = false, armed_ = false, atStart_ = true;
  long long lastDay_ = 0;
};

}  // namespace ak::app
