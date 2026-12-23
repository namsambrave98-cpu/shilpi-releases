// Runs one command named on the command line in a scene holding one of everything, answering each
// prompt with something sensible. It reports whether the command ran, and whether what is left is
// valid. A check that a command runs, not that it does what it should (command_audit does that).
#include "akriti/commands.hpp"
#include "akriti/document.hpp"
#include "akriti/geometry.hpp"

#include <cstdio>
#include <string>

using namespace ak;

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  Document d;
  std::string said;
  auto say = [&](const std::string& m) { said = m; };
  for (const char* l : {"Box 0,0,0 20,20 10", "Line 0,30,0 20,30,0", "Circle 40,0,0 8", "Polyline 0,40 10,45 20,40 30,45 enter",
                        "Plane 40,30 60,50", "MeshBox 70,0,0 90,20 10", "SubDBox 100,0,0 120,20 10", "Point 5,60,0",
                        "Text 0,70 Hello", "Sphere 40,60,10 6", "Rectangle 100,40 120,60"})
    try {
      d.clearSelection();
      CommandSession::runLine(d, l, Plane::worldXY(), say);
    } catch (const std::exception& e) { fprintf(stderr, "setup %s: %s\n", l, e.what()); }
  d.clearSelection();
  said.clear();
  const std::size_t before = d.objectIds().size();
  CommandSession s(d, say);
  s.cplane = Plane::worldXY();
  const Vec3 pts[] = {{0, 0, 0}, {20, 0, 0}, {20, 20, 0}, {0, 20, 0}, {10, 10, 10}};
  int at = 0, steps = 0;
  std::string how;
  try {
    s.start(argv[1]);
    while (s.status() == CommandSession::Status::Collecting && ++steps < 40) {
      const InputSpec* in = s.currentInput();
      if (!in) break;
      const std::string prompt = in->prompt;
      const bool repeat = in->repeat;
      if (in->kind == InputKind::Objects) {
        int want = std::max(1, in->minCount), got = 0;
        std::vector<ObjectId> ids;
        for (auto id : d.objectIds())
          if (auto o = d.get(id); o && (!in->filter || in->filter(*o)) && got < want) ids.push_back(id), ++got;
        if (ids.empty()) {
          if (in->minCount == 0) { s.enter(); continue; }
          how = "nothing in the scene fits: " + prompt;
          break;
        }
        // A second pick of the same kind takes another object.
        const std::size_t skip = steps > 1 && !repeat ? 1 : 0;
        if (!repeat) {
          std::vector<ObjectId> all;
          for (auto id : d.objectIds())
            if (auto o = d.get(id); o && (!in->filter || in->filter(*o))) all.push_back(id);
          s.feedText("#" + std::to_string(all[std::min(skip, all.size() - 1)]));
        } else {
          for (auto id : ids) if (s.status() == CommandSession::Status::Collecting) s.feedText("#" + std::to_string(id));
          if (s.currentInput() && s.currentInput()->prompt == prompt) s.enter();
        }
      } else if (in->kind == InputKind::Point) {
        if (repeat) {
          for (int i = 0; i < std::max(3, in->minCount); ++i) s.feedPoint(pts[at++ % 5]);
          if (s.currentInput() && s.currentInput()->prompt == prompt) s.enter();
        } else s.feedPoint(pts[at++ % 5]);
      } else {
        std::string v = in->defaultValue;
        if (v.empty()) v = in->kind == InputKind::Text ? "test" : in->kind == InputKind::Choice ? in->choices.at(0) : "2";
        s.feedText(v);
      }
    }
  } catch (const std::exception& e) {
    how = std::string("threw: ") + e.what();
  }
  const char* st[] = {"idle", "collecting", "done", "failed", "cancelled"};
  int bad = 0;
  for (auto id : d.objectIds())
    if (auto o = d.get(id); o && !o->shape.IsNull() && !geom::isValid(o->shape)) ++bad;
  printf("%s\t%s\t%d->%zu\tinvalid=%d\t%s %s\n", argv[1], st[int(s.status())], int(before), d.objectIds().size(), bad,
         said.c_str(), how.c_str());
  return 0;
}
