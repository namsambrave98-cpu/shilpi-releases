// The keys of the Structural screen, as a Tekla user's hands know them. The table is data, so
// the window, the Options list and the tests all read the same one.
#pragma once

#include <string>
#include <vector>

namespace ak::steel {

struct Key {
  const char* chord;    // "Ctrl+Q", "D", "Shift+H", "F3", "Alt+Left"
  const char* command;  // what runs ("" when the feature is not there yet)
  const char* message;  // said instead, when there is nothing to run
  const char* about;    // for the list of keys
};

const std::vector<Key>& keys();
const Key* keyFor(const std::string& chord);

// Typed while a point is wanted: "@x,y,z" from the last point, "$x,y,z" on the work plane,
// "!x,y,z" in the model. Returned as the program's own typing ("rx,y,z", "x,y,z", "wx,y,z");
// anything else comes back as it was.
std::string typedPoint(const std::string& text);

}  // namespace ak::steel
