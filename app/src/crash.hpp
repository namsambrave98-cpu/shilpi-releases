// When the program faults, it keeps a copy of what was not saved before it goes, and can
// start itself again.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace ak::app {

// `keep` writes the copies; it is called at most once, when the program is about to end.
void installCrashGuard(std::function<void()> keep);

// Starts this program once more with these arguments (UTF-8). False when it could not.
bool startAgain(const std::vector<std::string>& arguments);

}  // namespace ak::app
