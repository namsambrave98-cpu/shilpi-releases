// Lists from the model: assemblies, parts, material, bolts, welds, connections, drawings.
#pragma once

#include <akriti/document.hpp>

#include <string>
#include <vector>

namespace ak::steel {

struct Table {
  std::string name;
  std::vector<std::string> columns;
  std::vector<std::vector<std::string>> rows;
  std::string csv() const;
  std::string text() const;   // columns padded, for the command line
};

// "assembly", "assemblyparts", "part", "material", "bolt", "weld", "connection", "drawing".
std::vector<std::string> reportKinds();
Table report(const Document& doc, const std::string& kind);

}  // namespace ak::steel
