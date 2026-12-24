// Keyboard shortcuts and short names as Rhino keeps them: read from the files it writes, and
// put into words this program runs. Knows nothing of the window, so that it can be tested.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ak::app {

struct RhinoKeys {
  std::vector<std::pair<std::string, std::string>> keys;      // "Ctrl+Shift+E" and Rhino's macro; an empty one: the key does nothing
  std::vector<std::pair<std::string, std::string>> aliases;   // short name and macro
  std::vector<std::string> unread;                            // keys that have no counterpart here
  bool empty() const { return keys.empty() && aliases.empty(); }
};

// Any of: the settings file (XML), what OptionsExport writes, the text file of Options > Aliases,
// and plain lists such as "Ctrl+F2<tab>_Line". UTF-8 or UTF-16.
RhinoKeys readRhinoKeys(const std::string& file);

// "CtrlShiftF1", "Control + Shift + F1" -> "Ctrl+Shift+F1"; "" when that is no key.
std::string keysFromRhino(const std::string& name);

// What a name is here: 0 nothing, 1 a command, 2 a command that asks for nothing, 3 a short name of one.
using KnownCommand = std::function<int(const std::string&)>;
struct Translated {
  std::string line;       // steps with "; " between: "SelNone; Move"
  std::string missing;    // the first command in it that isn't here, or "a script"
};
Translated fromRhinoMacro(const std::string& macro, const KnownCommand& known);

}  // namespace ak::app
