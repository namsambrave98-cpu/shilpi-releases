// The plug-in that came with this Akriti, and Grasshopper's folder for plug-ins (Windows only).
#pragma once

#include <string>

namespace ak::app {

namespace ghsetup {
enum class PlugIn { NotHere, Missing, Older, Current };
PlugIn plugIn();
std::string install();     // a sentence saying what happened
std::string startRhino();  // the same
}  // namespace ghsetup

}  // namespace ak::app
