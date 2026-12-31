#pragma once
// The named layout: its tabs, and what each tool is called on a button (ribbon.cpp). Nothing here draws.
#include "toolbars.hpp"

namespace ak::app {

// The tabs in toolbars.hpp's terms: a gap's `tip` is the title of the group that follows. `main` has the relatives.
std::vector<Toolbar> ribbonBars(bool bim, const Toolbar* main);
std::vector<Toolbar> structuralRibbon(const Toolbar* main);             // the Structural screen's tabs
std::string ribbonTab(const std::string& classic);                       // "Curve" for "Curve Tools"
std::string toolName(const std::string& line, const std::string& bar);   // "Loft", "Zoom to all"; `bar` is where it stands

}  // namespace ak::app
