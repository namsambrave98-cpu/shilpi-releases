// How the parts engine holds up on a very large model: N beams, each a different length,
// each with 16 holes. Prints the times and the memory used.
//   parts_speed [count] [hole sides, 0 = no holes drawn | exact]
#include <akriti/mesh.hpp>
#include <akriti/parts/light.hpp>
#include <akriti/parts/solid.hpp>
#include <akriti/tessellate.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace ak;

static double residentMb() {
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line))
    if (line.rfind("VmRSS:", 0) == 0) return std::atof(line.c_str() + 6) / 1024;
  return 0;
}

static parts::Part beam(int i) {
  parts::Part p;
  p.section = *parts::Catalogue::instance().find(i % 3 == 0 ? "ISMB300" : i % 3 == 1 ? "ISMB250" : "ISMB200");
  p.length = 2000 + (i % 100000) * 0.05;
  const double h = p.section.h;
  for (double x : {40.0, 100.0, p.length - 100, p.length - 40})
    for (double y : {-h / 6, h / 6}) p.holes.push_back({{x, y, 0}, {0, 0, 1}, 22});
  for (double x : {600.0, 700.0})
    for (double z : {-35.0, 35.0})
      for (double side : {1.0, -1.0}) p.holes.push_back({{x, side * h / 2, z}, {0, 1, 0}, 18, 0, {1, 0, 0}, -30, 30});
  return p;
}

int main(int argc, char** argv) {
  const int n = argc > 1 ? std::atoi(argv[1]) : 10000;
  const bool exact = argc > 2 && !std::strcmp(argv[2], "exact");
  const int sides = argc > 2 && !exact ? std::atoi(argv[2]) : 12;
  using clock = std::chrono::steady_clock;
  const auto ms = [](clock::time_point a) { return std::chrono::duration<double, std::milli>(clock::now() - a).count(); };
  const double base = residentMb();

  auto t = clock::now();
  std::vector<parts::Part> all;
  all.reserve(n);
  for (int i = 0; i < n; ++i) all.push_back(beam(i));
  std::printf("%d parts as numbers: %.0f ms, %.0f MB\n", n, ms(t), residentMb() - base);

  if (exact) {
    t = clock::now();
    std::vector<TopoDS_Shape> keep;
    for (int i = 0; i < n; ++i) keep.push_back(parts::exactSolid(all[i]));
    std::printf("exact solids: %.0f ms, %.0f MB\n", ms(t), residentMb() - base);
    return 0;
  }

  t = clock::now();
  std::vector<TopoDS_Shape> shapes;
  shapes.reserve(n);
  std::size_t verts = 0;
  for (int i = 0; i < n; ++i) {
    parts::Part drawnPart = all[i];
    if (sides == 0) drawnPart.holes.clear();
    Mesh m = parts::lightMesh(drawnPart, sides);
    verts += m.v.size();
    shapes.push_back(mesh::toShape(std::move(m)));
  }
  std::printf("light shapes: %.0f ms, %.0f MB, %zu corners each on average\n", ms(t), residentMb() - base, verts / n);

  t = clock::now();
  std::vector<DisplayMesh> drawn;
  drawn.reserve(n);
  std::size_t tris = 0;
  for (auto& s : shapes) {
    drawn.push_back(tessellate(s, {}));
    tris += drawn.back().triangleCount();
  }
  std::printf("triangles for the screen: %.0f ms, %.0f MB in all, %zu triangles\n", ms(t), residentMb() - base, tris);
  return 0;
}
