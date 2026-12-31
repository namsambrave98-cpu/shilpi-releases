// The component families, each adding its own to the list.
#pragma once

#include <akriti/steel/component.hpp>

#include <vector>

namespace ak::steel::joint {
void addPlateComponents(std::vector<ComponentDef>& all);
void addColumnComponents(std::vector<ComponentDef>& all);
void addSpliceComponents(std::vector<ComponentDef>& all);
void addBraceComponents(std::vector<ComponentDef>& all);
}  // namespace ak::steel::joint
