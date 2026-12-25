// Heavy work beside the window: the geometry runs on a thread of its own while the window goes
// on answering, says what it is doing and takes Esc (see core/include/akriti/work.hpp).
#pragma once

#include <functional>
#include <string>

struct GLFWwindow;

namespace ak::app {

struct BusyHost {
  GLFWwindow* window = nullptr;
  std::function<bool()> runInPlace;                        // screens that must not be interrupted
  std::function<void(const std::string& what)> forceStop;  // ends this program and starts it again
  std::function<std::string()> title;                      // the window's usual title
  std::function<void()> closeAsked;                        // the close button was pressed meanwhile
};

void installBusy(BusyHost host);

}  // namespace ak::app
