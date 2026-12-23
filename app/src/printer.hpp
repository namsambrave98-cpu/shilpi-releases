// Pages to a printer at their true size, through the system's own print window. Windows
// only for now; elsewhere available() is false and PDF is the way.
#pragma once

#include <akriti/layouts.hpp>

#include <string>
#include <vector>

namespace ak::app::printer {

bool available();
// Shows the print window with the first page's paper chosen, then prints. Says what
// happened, or "" when it was cancelled. Throws when the printer refuses.
std::string print(const std::vector<layouts::Page>& pages, const std::string& name);

}  // namespace ak::app::printer
