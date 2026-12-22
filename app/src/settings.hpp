// Small key=value settings for the Model screen, kept between sessions in the
// user's own Akriti folder (LOCALAPPDATA\Akriti on Windows, ~/.local/share/akriti elsewhere).
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace ak::app {

std::filesystem::path settingsFolder();  // made if missing
std::filesystem::path programFolder();   // where the running program is
std::map<std::string, std::string> loadModelSettings();
void saveModelSettings(const std::map<std::string, std::string>& values);

}  // namespace ak::app
