// Small key=value settings for the Model screen, kept between sessions in the
// user's own Akriti folder (LOCALAPPDATA\Akriti on Windows, ~/.local/share/akriti elsewhere).
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace ak::app {

std::filesystem::path settingsFolder();  // made if missing
std::filesystem::path programFolder();   // where the running program is
void systemBeep();                       // the computer's own short sound, where it has one
std::map<std::string, std::string> loadModelSettings();
void saveModelSettings(const std::map<std::string, std::string>& values);

// The graphics chosen in Options > View, as render::graphicsKey() writes it ("auto" when never chosen). In a
// file of its own, so that a second open copy saving its settings cannot put an old choice back.
std::string loadGraphicsKey();
void saveGraphicsKey(const std::string& key);  // also forgets an earlier failed start, so it is tried again
// Vulkan and OpenGL drivers can take the program down while it starts. A note is left before such a start and
// taken away once a picture is on the screen; a note left behind says not to try that one again.
bool graphicsStartFailed(const std::string& key);
void noteGraphicsStarting(const std::string& key);
void noteGraphicsStarted();  // takes away this program's own note

}  // namespace ak::app
