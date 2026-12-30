// The figures the sculpt tools are judged by. Needs only the sculpt sources:
//   g++ -std=c++20 -O2 -Icore/include tools/sculpt_bench/bench.cpp $(ls core/src/sculpt/*.cpp | grep -v bridge) -lpthread -o sculpt_bench
//   ./sculpt_bench [remesh|repeat|offset|other|levels|brush|brushes|forms|hide] [levels of the ball, 8]
#include "shapes.hpp"

#include <akriti/sculpt/session.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace shapes;

namespace {

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void row(const char* what, const TriMesh& old, const TriMesh& made, double cell, double seconds) {
  const Off all = off(old.v, made), sharp = off(onSharpEdges(old, 30), made), rim = off(onRims(old), rimsAsFaces(made));
  const Report r = report(made);
  std::printf("%-22s %8zu -> %8zu tris %6.2f s | mean off %.4f, most %.4f | sharp edge %.4f of a cell | rim %.4f of a cell | open %zu, bad %zu, parts %zu\n", what,
              old.t.size(), made.t.size(), seconds, all.mean, all.most, sharp.most / cell, rim.most / cell, r.openEdges, r.badEdges, r.parts);
  std::fflush(stdout);
}

double cellOf(const TriMesh& m, int resolution) {
  const V3 z = bounds(m).size();
  return std::max({z.x, z.y, z.z}) / resolution;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string which = argc > 1 ? argv[1] : "";
  const int fine = argc > 2 ? std::atoi(argv[2]) : 8;
  auto wanted = [&](const char* name) { return which.empty() || which == name; };
  const TriMesh ball = roughBall(fine), part = bracket(30), sail = leaf(300);

  if (wanted("remesh"))
    for (const auto& [name, m] : {std::pair<const char*, const TriMesh*>{"bracket", &part}, {"leaf", &sail}, {"ball", &ball}})
      for (int res : {128, 256, 512}) {
        DynaMeshOptions o;
        o.resolution = res;
        const double t = now();
        const TriMesh made = dynamesh(*m, o);
        row((std::string("DynaMesh ") + name + " " + std::to_string(res)).c_str(), *m, made, cellOf(*m, res), now() - t);
      }
  if (wanted("repeat")) {
    const TriMesh start = roughBall(std::min(fine, 7));
    TriMesh m = start;
    for (int i = 1; i <= 10; ++i) {
      m = dynamesh(m, {});
      if (i == 1 || i == 10) std::printf("DynaMesh 256 of the ball, %2d times: mean off %.4f\n", i, off(start.v, m).mean);
    }
  }
  if (wanted("offset"))
    for (float d : {2.0f, -2.0f, 6.0f}) {
      const double t = now();
      const TriMesh made = offsetSurface(part, d, 256);
      row(("Offset bracket " + std::to_string(int(d))).c_str(), part, made, cellOf(part, 256), now() - t);
    }
  if (wanted("other")) {
    double t = now();
    DecimateOptions d;
    d.target = ball.t.size() / 8;
    TriMesh made = decimate(ball, d);
    row("Decimate ball to 1/8", ball, made, cellOf(ball, 256), now() - t);
    RemeshOptions z;
    z.target = 100000;
    t = now();
    made = remesh(ball, z);
    row("ZRemesher ball 100k", ball, made, cellOf(ball, 256), now() - t);
    t = now();
    made = quadFlow(ball, z);
    row("quadFlow ball 100k", ball, made, cellOf(ball, 256), now() - t);
  }
  if (wanted("levels")) {
    Session s(ball);
    double t = now();
    s.divide();
    std::printf("Divide to %zu tris: %.2f s, %.2f GB held\n", s.triangles(), now() - t, double(s.bytes()) / 1e9);
    const TriMesh top = s.mesh();
    t = now(), s.goTo(1), std::printf("  down %.2f s", now() - t);
    t = now(), s.goTo(2), std::printf(", up %.2f s, %s\n", now() - t, s.mesh().v == top.v ? "the same numbers again" : "NOT THE SAME");
    DynaMeshOptions o;
    o.resolution = 64;
    Session again(ball);
    t = now();
    again.replaceAndRelevel(dynamesh(ball, o));
    std::printf("DynaMesh 64 with the detail as %d levels, %zu tris: %.2f s, mean off %.4f\n", again.levels(), again.triangles(), now() - t, off(ball.v, again.mesh()).mean);
  }
  if (wanted("brush")) {
    double t = now();
    Session s(ball);
    std::printf("Open %zu tris: %.2f s, %.0f bytes a triangle\n", s.triangles(), now() - t, double(s.bytes()) / double(s.triangles()));
    for (float radius : {5.0f, 15.0f, 30.0f}) {
      BrushSettings b;
      b.brush = Brush::ClayBuildup, b.radius = radius, b.intensity = 0.4f;
      s.beginStroke(b, {}, {});
      double worst = 0, sum = 0;
      for (int i = 0; i < 12; ++i) {
        Hit h;
        if (!s.raycast({-20 + float(i) * 3, 8, 400}, {0, 0, -1}, h)) continue;
        Dab dab;
        dab.centre = h.point, dab.view = {0, 0, 1};
        t = now();
        s.dab(dab);
        worst = std::max(worst, now() - t), sum += now() - t;
      }
      s.endStroke();
      std::printf("  a dab %.0f wide: %.1f ms, worst %.1f ms\n", radius * 2, sum / 12 * 1000, worst * 1000);
    }
  }
  if (wanted("brushes")) {  // every brush, 30 wide, and the first stamp of those that take hold
    Session s(ball);
    std::printf("Brushes on %zu triangles, 30 wide (first dab, mean of the rest):\n", s.triangles());
    for (int k = 0; k <= int(Brush::Count) + 3; ++k) {
      BrushSettings b;
      b.radius = 15, b.intensity = 0.5f;
      b.brush = k < int(Brush::Count) ? Brush(k) : Brush::Standard;
      const int masks = k - int(Brush::Count);
      if (masks == 0) b.feel.byPart = true;
      if (masks == 1) b.feel.byReach = true;
      if (masks == 2) b.feel.byGroup = b.feel.byRim = true;
      if (masks == 3) b.feel.accumulate = false;
      const double begun = now();
      s.beginStroke(b, {}, {});
      const double start = now() - begun;
      double first = 0, sum = 0;
      int n = 0;
      for (int i = 0; i < 9; ++i) {
        Hit h;
        if (!s.raycast({-20 + float(i) * 3, 8, 400}, {0, 0, -1}, h)) continue;
        Dab dab;
        dab.centre = h.point, dab.view = {0, 0, 1}, dab.drag = {0, float(i), float(i)};
        const double t = now();
        s.dab(dab);
        if (!n++) first = now() - t;
        else sum += now() - t;
      }
      s.endStroke();
      s.undo();
      const char* names[] = {"by part", "by reach", "by group and rim", "no accumulate"};
      std::printf("  %-18s start %5.1f ms, first %6.1f ms, then %5.1f ms\n", masks >= 0 ? names[masks] : brushName(b.brush), start * 1000, first * 1000, sum / (n - 1) * 1000);
    }
  }
  if (wanted("forms")) {  // the whole-form tools at full strength, the gizmo, layers
    Session s(ball);
    std::printf("Whole form on %zu triangles:\n", s.triangles());
    for (int f = 0; f < int(Form::Count); ++f) {
      FormChange c;
      c.form = Form(f), c.amount = 1;
      const double t = now();
      s.deform(c);
      std::printf("  %-18s %.2f s\n", formName(c.form), now() - t);
      s.undo();
    }
    s.beginTransform();
    double t = now();
    s.transform({1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 0});
    std::printf("  a gizmo step %.0f ms\n", (now() - t) * 1000);
    s.endTransform();
    t = now(), s.addLayer("a"), std::printf("  new layer %.0f ms", (now() - t) * 1000);
    t = now(), s.stopRecording(), std::printf(", stop %.0f ms", (now() - t) * 1000);
    t = now(), s.setLayerStrength(0, 0.5f), std::printf(", strength %.0f ms, %.2f GB held\n", (now() - t) * 1000, double(s.bytes()) / 1e9);
  }
  if (wanted("hide")) {
    Session s(ball);
    ScreenArea a;
    a.shape = {{0, -1e4f}, {1e4f, -1e4f}, {1e4f, 1e4f}, {0, 1e4f}};
    a.project = [](const V3& p, float& x, float& y) { x = p.x, y = p.y; return true; };
    double t = now();
    s.hideArea(a, true);
    std::printf("hide half of %zu triangles: %.3f s", s.triangles(), now() - t);
    t = now();
    s.showAll();
    std::printf(", show all: %.3f s\n", now() - t);
  }
}
