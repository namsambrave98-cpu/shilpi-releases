#include <akriti/nesting.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <cstring>
using namespace ak::nest;
int main(int argc, char** argv) {
  std::ifstream in("nested.json");
  const auto j = nlohmann::json::parse(in);
  auto poly = [](const nlohmann::json& p) { Poly q; for (auto& v : p["pts"]) q.push_back({v[0].get<double>(), v[1].get<double>()}); return q; };
  std::vector<Part> parts;
  std::vector<V> origin;
  std::vector<int> sheetOf;
  std::vector<std::string> names;
  for (auto& p : j["profiles"]) {
    Part part;
    Poly o = poly(p);
    V lo{1e300, 1e300};
    for (V v : o) lo.x = std::min(lo.x, v.x), lo.y = std::min(lo.y, v.y);
    for (V v : o) part.outline.push_back({v.x - lo.x, v.y - lo.y});
    origin.push_back(lo);
    sheetOf.push_back(static_cast<int>(std::floor((lo.x + 1) / 3150)));
    parts.push_back(part);
  }
  int stray = 0;
  for (auto& h : j["holes"]) {
    const Poly q = poly(h);
    bool in = false;
    for (std::size_t i = 0; i < parts.size() && !in; ++i) {
      const V at{q[0].x - origin[i].x, q[0].y - origin[i].y};
      if (contains(parts[i].outline, at)) {
        Poly local;
        for (V v : q) local.push_back({v.x - origin[i].x, v.y - origin[i].y});
        parts[i].holes.push_back(local);
        in = true;
      }
    }
    stray += !in;
  }
  double outer = 0;
  for (auto& p : parts) outer += area(p.outline);
  std::printf("%zu parts, %d holes on no part, outline area %.3f m2\n", parts.size(), stray, outer / 1e6);
  Options o;
  o.width = 3000;
  o.height = 1500;
  o.margin = 10;
  o.gap = 5;
  if (argc > 1 && std::strcmp(argv[1], "check") == 0) {
    // NestFab's own layout, as drawn: how close do its parts come?
    std::vector<Placement> pl;
    for (std::size_t i = 0; i < parts.size(); ++i) pl.push_back({static_cast<int>(i), 0, sheetOf[i], origin[i].x - 3150.0 * sheetOf[i], origin[i].y, 0, false});
    for (double g : {5.0, 4.9, 4.0, 2.0, 0.01}) {
      o.gap = g;
      o.margin = 0;
      const auto c = check(parts, pl, o);
      double least = 1e9;
      int edge = 0;
      for (auto& x : c) { if (x.b >= 0) least = std::min(least, x.distance); else ++edge; }
      std::printf("pairs closer than %.2f: %zu (least %.3f), off sheet %d\n", g, c.size() - edge, c.size() - edge ? least : -1.0, edge);
    }
    double mx = 1e9;
    for (std::size_t i = 0; i < parts.size(); ++i)
      for (V v : parts[i].outline) { const V w = pl[i].apply(v); mx = std::min({mx, w.x, w.y, 3000 - w.x, 1500 - w.y}); }
    std::printf("least distance to sheet edge %.3f\n", mx);
    return 0;
  }
  o.seconds = argc > 1 ? std::atof(argv[1]) : 60;
  o.threads = 1;
  o.seed = argc > 2 ? std::atoi(argv[2]) : 1;
  const auto t0 = std::chrono::steady_clock::now();
  o.progress = [&](double d) {
    static double last = -1;
    if (d - last > 0.05) { last = d; std::fprintf(stderr, "  %.0f%% %.0fs\n", 100 * d, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
  };
  const Result r = nest(parts, o);
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const auto clashes = check(parts, r.placements, o);
  double used = 0;
  for (std::size_t s = 0; s < r.sheets.size(); ++s) used += (s + 1 == r.sheets.size() ? r.sheets[s].length : o.width) * o.height;
  std::printf("took %.0fs: %d placed, %d missing, %zu sheets, last filled to %.0f, outline area/full sheets %.2f%%, /used length %.2f%%, clashes %zu\n", took, r.placed(), r.missing(),
              r.sheets.size(), r.sheets.back().length, 100 * outer / (r.sheets.size() * o.width * o.height), 100 * outer / used, clashes.size());
  for (const auto& s : r.sheets) std::printf("  %d pieces %.1f%% len %.0f\n", s.parts, 100 * s.usage, s.length);
  nlohmann::json out;
  for (auto& p : r.placements) out.push_back({p.part, p.sheet, p.x, p.y, p.angle});
  std::ofstream("ours_" + std::to_string(static_cast<int>(o.seconds)) + "_" + std::to_string(o.seed) + ".json") << out.dump();
}
