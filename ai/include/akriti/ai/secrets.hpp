// Keys for AI services, kept in the system's own store and nowhere else: never in a
// model, a settings file or a log. Windows uses the Credential Manager. Elsewhere a key
// is held in memory only until Akriti closes.
#pragma once

#include <string>

namespace ak::ai {

bool secretStoreLasts();  // false: only until the program closes
bool saveSecret(const std::string& name, const std::string& value);
std::string loadSecret(const std::string& name);  // empty when there is none
bool hasSecret(const std::string& name);
void forgetSecret(const std::string& name);
void wipe(std::string& s);  // overwrites, then empties

}  // namespace ak::ai
