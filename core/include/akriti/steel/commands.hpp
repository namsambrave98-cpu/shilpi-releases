// The Structural mode's commands, and the text forms of spacing they read.
#pragma once

#include <akriti/commands.hpp>
#include <akriti/steel/model.hpp>

#include <string>
#include <vector>

namespace ak::steel {

void registerSteelCommands(CommandRegistry& r);
// Files and folders named without a place (NC_Files, Drawings, list.csv) go in here. Empty: where the
// program was started, as a command line expects.
void setOutputFolder(const std::string& folder);
// "0 4*6000" or "70 2*60": each number, or count*number repeated. Commas and spaces separate.
std::vector<double> spread(const std::string& text);
// The same read as places: each step added to the one before (grid X and Y).
std::vector<double> places(const std::string& text);
// Sets one property of a steel object by name ("profile", "class", "rotation"...). False when
// the object has no such property; throws with why when the value will not do.
bool setProperty(Entity& e, const std::string& key, const std::string& value);
// Every property of a steel object, by the same names.
std::vector<std::pair<std::string, std::string>> properties(const Entity& e);

}  // namespace ak::steel
