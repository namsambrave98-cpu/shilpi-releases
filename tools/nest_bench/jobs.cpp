// Runs the nester on made-up jobs of many sheets and prints how many it took.
//   nest_jobs <strips|brackets> <parts> <seconds> <threads> <seed> [trace]
// "sheets" counts the last sheet by the length used, so that 14.30 is fourteen full sheets and 0.30 of one.
//   strips    curved, tapering, each one different, any angle, 3000 x 1500, gap 5, edge 10 (like a job of
//             hair strips cut from sheet metal)
//   brackets  a few dozen kinds in several copies, some with holes, any angle, 2500 x 1250, gap 4, edge 8
#include <akriti/nesting.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

using namespace ak::nest;

namespace {

std::mt19937 g(7);
double pick(double a, double b) { return a + (b - a) * (g() / 4294967296.0); }

Part strip() {
  Part p;
  const double length = pick(400, 1500), width = pick(35, 115), bend = pick(-1.6, 1.6), wave = pick(-1, 1);
  const int n = 24;
  Poly back;
  double x = 0, y = 0, a = 0;
  for (int i = 0; i <= n; ++i) {
    const double t = double(i) / n, w = width / 2 * std::pow(std::sin(3.14159 * (0.06 + 0.88 * t)), 0.6);
    p.outline.push_back({x + w * std::sin(a), y - w * std::cos(a)});
    back.push_back({x - w * std::sin(a), y + w * std::cos(a)});
    a += (bend + wave * std::sin(6.28 * t)) / n;
    x += length / n * std::cos(a), y += length / n * std::sin(a);
  }
  p.outline.insert(p.outline.end(), back.rbegin(), back.rend());
  return p;
}

Poly ring(double r, int n) {
  Poly p;
  for (int i = 0; i < n; ++i) p.push_back({r * std::cos(i * 6.283185307 / n), r * std::sin(i * 6.283185307 / n)});
  return p;
}

Part bracket(int kind) {
  Part p;
  const double w = pick(120, 700), h = pick(90, 480);
  switch (kind % 6) {
    case 0: p.outline = {{0, 0}, {w, 0}, {w, h * .3}, {w * .3, h * .3}, {w * .3, h}, {0, h}}; break;
    case 1: p.outline = {{0, 0}, {w, 0}, {w * .6, h}}; break;
    case 2: p.outline = ring(h / 2, 48), p.holes = {ring(h * .33, 32)}; break;
    case 3: p.outline = {{0, 0}, {w, 0}, {w, h}, {w * .75, h}, {w * .75, h * .35}, {w * .25, h * .35}, {w * .25, h}, {0, h}}; break;
    case 4: p.outline = {{0, 0}, {w, 0}, {w * .85, h}, {w * .15, h}}; break;
    default: p.outline = {{0, 0}, {w, 0}, {w, h * .4}, {w * .55, h}, {0, h * .7}}; break;
  }
  return p;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 6) { std::fprintf(stderr, "nest_jobs <strips|brackets> <parts> <seconds> <threads> <seed> [trace]\n"); return 2; }
  const bool strips = !std::strcmp(argv[1], "strips");
  const int count = std::atoi(argv[2]);
  std::vector<Part> parts;
  Options o;
  if (strips) {
    o.width = 3000, o.height = 1500, o.gap = 5, o.margin = 10;
    for (int i = 0; i < count; ++i) parts.push_back(strip());
  } else {
    o.width = 2500, o.height = 1250, o.gap = 4, o.margin = 8;
    for (int left = count, k = 0; left > 0; ++k) {
      parts.push_back(bracket(k));
      parts.back().quantity = std::min(left, 2 + static_cast<int>(g() % 9));
      left -= parts.back().quantity;
    }
  }
  o.tolerance = std::min(0.15, o.gap * 0.1);
  o.seconds = std::atof(argv[3]), o.threads = std::atoi(argv[4]), o.seed = static_cast<std::uint64_t>(std::atoi(argv[5]));
  double net = 0;
  for (const Part& p : parts) net += netArea(p) * p.quantity;
  const auto t0 = std::chrono::steady_clock::now();
  const auto took = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
  const auto sheets = [&](const Result& r) { return r.sheets.empty() ? 0 : static_cast<double>(r.sheets.size()) - 1 + r.sheets.back().length / o.width; };
  if (argc > 6) o.better = [&](const Result& r) { std::printf("  %6.1f s  %.3f\n", took(), sheets(r)), std::fflush(stdout); };
  const Result r = nest(parts, o);
  std::printf("%-8s %4d parts  seed %s  sheets %.3f  (area alone %.2f)  missing %d  clashes %zu  %.0f s\n", argv[1], count, argv[5], sheets(r),
              net / (o.width * o.height), r.missing(), check(parts, r.placements, o, r.sheets).size(), took());
}
