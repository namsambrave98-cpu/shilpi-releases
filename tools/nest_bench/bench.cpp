// Runs the nester on the published strip-packing sets (the JSON used by sparrow and jagua-rs)
// and prints how densely it packed: part area over the strip used.
//   nest_bench <seconds> <threads> <instance.json> ...
#include <akriti/nesting.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

using namespace ak::nest;

int main(int argc, char** argv) {
  if (argc < 4) { std::fprintf(stderr, "nest_bench <seconds> <threads> <instance.json> ...\n"); return 2; }
  for (int a = 3; a < argc; ++a) {
    std::ifstream in(argv[a]);
    const auto j = nlohmann::json::parse(in);
    std::vector<Part> parts;
    for (const auto& it : j.at("items")) {
      Part p;
      p.quantity = it.at("demand").get<int>();
      const auto& shape = it.at("shape");
      const auto& data = shape.at("type") == "simple_polygon" ? shape.at("data") : shape.at("data").at("outer");
      for (const auto& q : data) p.outline.push_back({q[0].get<double>(), q[1].get<double>()});
      if (p.outline.size() > 1 && std::hypot(p.outline.front().x - p.outline.back().x, p.outline.front().y - p.outline.back().y) < 1e-9) p.outline.pop_back();
      bool free = false;
      if (it.contains("orientation")) {
        const auto& r = it.at("orientation").at("rotation");
        if (r.at("mode") == "discrete")
          for (const auto& d : r.at("angles")) p.angles.push_back(d.get<double>() * 3.14159265358979323846 / 180);
        else free = r.at("mode") == "continuous";
      }
      if (p.angles.empty() && !free) p.angles = {0};
      parts.push_back(std::move(p));
    }
    Options o;
    o.width = 0;
    o.height = j.at("strip_height").get<double>();
    o.margin = 0;
    o.gap = 0;
    o.tolerance = 0;
    o.seconds = std::atof(argv[1]);
    o.threads = std::atoi(argv[2]);
    const auto t0 = std::chrono::steady_clock::now();
    const Result r = nest(parts, o);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double area = 0;
    for (const auto& s : r.sheets) area += s.partArea;
    Options c = o;
    const auto clashes = check(parts, r.placements, c);
    std::printf("%-12s parts %3d missing %d  length %.2f  density %.2f%%  clashes %zu  %.0fs\n", j.value("name", "?").c_str(), r.placed(), r.missing(),
                r.sheets.empty() ? 0 : r.sheets[0].length, r.sheets.empty() ? 0 : 100 * area / (r.sheets[0].length * o.height), clashes.size(), took);
    std::fflush(stdout);
  }
}
