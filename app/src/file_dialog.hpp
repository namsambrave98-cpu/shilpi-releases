// Native open/save dialogs without extra libraries:
// Windows common dialogs, zenity or kdialog on Linux, AppleScript on macOS.
// Returns an empty string when the user cancels or no dialog is available.
#pragma once

#include <string>
#include <vector>

namespace ak::app {

struct FileFilter {
  std::string name;                     // "Rhino 3D"
  std::vector<std::string> extensions;  // {"3dm"}
};

std::string openFileDialog(const std::string& title, const std::vector<FileFilter>& filters);
std::string saveFileDialog(const std::string& title, const std::vector<FileFilter>& filters, const std::string& defaultName);
bool nativeDialogsAvailable();

}  // namespace ak::app
