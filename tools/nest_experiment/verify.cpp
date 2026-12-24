// Checks a layout JSON [part, sheet, x, y, angle] against the parts with the exact check.
#include <akriti/nesting.hpp>
#include <nlohmann/json.hpp>
#include <cstdio>
#include <fstream>
#include <set>
using namespace ak::nest;
int main(int, char** argv) {
  std::ifstream in("nested.json"), lay(argv[1]);
  const auto j = nlohmann::json::parse(in), l = nlohmann::json::parse(lay);
  std::vector<Part> parts;
  for (auto& p : j["profiles"]) {
    Part part; V lo{1e300, 1e300};
    for (auto& v : p["pts"]) lo.x = std::min(lo.x, v[0].get<double>()), lo.y = std::min(lo.y, v[1].get<double>());
    for (auto& v : p["pts"]) part.outline.push_back({v[0].get<double>() - lo.x, v[1].get<double>() - lo.y});
    parts.push_back(part);
  }
  std::vector<Placement> pl; std::set<int> seen; int sheets = 0;
  for (auto& q : l) { pl.push_back({q[0], 0, q[1], q[2], q[3], q[4], q.size() > 5 ? q[5].get<bool>() : false}); seen.insert(q[0].get<int>()); sheets = std::max(sheets, q[1].get<int>() + 1); }
  Options o; o.width = 3000; o.height = 1500; o.margin = 10; o.gap = 5;
  std::printf("%zu placements, %zu different parts of %zu, %d sheets, %zu clashes\n", pl.size(), seen.size(), parts.size(), sheets, check(parts, pl, o).size());
}
