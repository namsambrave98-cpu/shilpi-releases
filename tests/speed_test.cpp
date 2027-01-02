// How large files do: memory and time for a drawing, for different and repeated 3D parts, for saving, opening and
// STEP. Run it before and after a change that may slow large files down:
//
//   akriti_speed            the full sizes, about a minute
//   akriti_speed 0.1        a tenth of them
//   akriti_speed --check    small, and fails when something grows much faster than the file does (ctest runs this)
//
// Figures are for comparing two versions on the same computer. Memory is only counted where glibc says it.
#include <akriti/blocks.hpp>
#include <akriti/document.hpp>
#include <akriti/draft/db.hpp>
#include <akriti/io.hpp>
#include <akriti/onefile.hpp>
#include <akriti/tessellate.hpp>
#ifdef AKRITI_SPEED_RENDER
#include <akriti/render/viewport.hpp>
#endif

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_Printer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ListOfShape.hxx>
#include <gp_Trsf.hxx>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace ak;
namespace fs = std::filesystem;

namespace {

double heapKB() {
#ifdef __GLIBC__
  const auto m = mallinfo2();
  return double(m.uordblks + m.hblkhd) / 1024;
#else
  return 0;
#endif
}
struct Watch {
  std::chrono::steady_clock::time_point from = std::chrono::steady_clock::now();
  double ms() const { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); }
};
// The quickest of a few goes: the others were held up by something else.
double best(int times, const std::function<void()>& f) {
  double t = 1e300;
  for (int i = 0; i < times; ++i) {
    Watch w;
    f();
    t = std::min(t, w.ms());
  }
  return t;
}

int failures = 0;
bool checking = false;
void limit(const char* what, double is, double most) {
  if (!checking) return;
  const bool ok = is <= most;
  std::printf("  %s %s: %.2f, at most %.2f\n", ok ? "ok  " : "FAIL", what, is, most);
  failures += !ok;
}
void line(const char* what, double value, const char* unit) { std::printf("  %-52s %12.*f %s\n", what, value < 10 ? 3 : value < 100 ? 1 : 0, value, unit); }

// A steel I beam, 400 high, with 16 bolt holes in its web.
TopoDS_Shape beam(double length) {
  const double h = 200, b = 90, w = 4.3, f = 13.5;
  BRepBuilderAPI_MakePolygon p;
  for (auto [x, y] : {std::pair{-b, -h}, {b, -h}, {b, -h + f}, {w, -h + f}, {w, h - f}, {b, h - f}, {b, h}, {-b, h}, {-b, h - f}, {-w, h - f}, {-w, -h + f}, {-b, -h + f}}) p.Add(gp_Pnt(x, y, 0));
  p.Close();
  TopTools_ListOfShape whole, holes;
  whole.Append(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(p.Wire()).Face(), gp_Vec(0, 0, length)).Shape());
  for (int k = 0; k < 8; ++k)
    for (int s : {-1, 1}) holes.Append(BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(-10, s * 70, 100 + k * 80), gp_Dir(1, 0, 0)), 11, 20).Shape());
  BRepAlgoAPI_Cut cut;
  cut.SetArguments(whole), cut.SetTools(holes);
  cut.Build();
  return cut.Shape();
}
TopLoc_Location spot(int i) {
  gp_Trsf t;
  t.SetTranslation(gp_Vec((i % 100) * 600.0, (i / 100) * 600.0, 0));
  return TopLoc_Location(t);
}
void beams(Document& d, int n) {
  d.begin("Make");
  for (int i = 0; i < n; ++i) d.addShape(beam(1500 + i * 7).Moved(spot(i)));
  d.commit(), d.clearUndo();
}

void drawing(int n) {
  using namespace ak::draft;
  std::printf("2D drawing, %d objects\n", n);
  std::mt19937_64 r(1);
  const double wide = std::sqrt(double(n)) * 2000;
  std::uniform_real_distribution<double> u(0, wide), small(-1000, 1000);
  const double before = heapKB();
  MemDb db;
  Watch made;
  db.begin("Make");
  for (int i = 0; i < n; ++i) {
    const P2 p{u(r), u(r)};
    switch (i % 10) {
      case 0: db.add(makeText(p, "A-" + std::to_string(i % 999), 250)); break;
      case 1: db.add(makeCircle(p, 100 + std::fabs(small(r)) / 4)); break;
      case 2: db.add(makePolyline({p, p + P2{small(r), 0}, p + P2{small(r), small(r)}, p + P2{0, small(r)}}, true)); break;
      default: db.add(makeLine(p, p + P2{small(r), small(r)}));
    }
  }
  db.commit(), db.clearUndo();
  line("made", made.ms(), "ms");
  line("memory, each", (heapKB() - before) / n, "KB");
  auto look = [&](int times) {
    std::size_t found = 0;
    for (int i = 0; i < times; ++i) {
      const P2 p{u(r), u(r)};
      found += db.inBox({p, p + P2{3000, 3000}}).size();
    }
    return found;
  };
  look(1);
  const double plain = best(3, [&] { look(5); }) / 5;
  look(40);
  const double quick = best(3, [&] { look(200); }) / 200;
  db.begin("Edit");
  for (int i = 0; i < 50; ++i) db.set(db.order()[std::size_t(i * 7)], makeLine({u(r), u(r)}, {u(r), u(r)}));
  db.commit();
  const double after = best(3, [&] { look(200); }) / 200;
  line("what is near the cursor, one by one", plain, "ms");
  line("the same with the search tree", quick, "ms");
  line("and right after an edit", after, "ms");
  limit("the tree against looking at everything", quick / plain, 0.35);
  limit("the tree after an edit", after / plain, 0.6);
}

// The same drawing as 3D mode shows it: every object of the drawing gets one in the model.
void shown(const char* what, int n, const std::function<ak::draft::Entity(int, ak::draft::P2)>& make, double most) {
  using namespace ak::draft;
  const double wide = std::sqrt(double(n)) * 2000;
  std::mt19937_64 r(2);
  std::uniform_real_distribution<double> u(0, wide);
  MemDb db;
  db.begin("Make");
  for (int i = 0; i < n; ++i) db.add(make(i, {u(r), u(r)}));
  db.commit(), db.clearUndo();
  Document d;
  onefile::Links links;
  const double before = heapKB();
  Watch first;
  onefile::sync(db, d, links, onefile::Side::Drawing);
  const double ms = first.ms();
  d.clearUndo(), db.clearUndo();
  const double each = (heapKB() - before) / n;
  const double again = best(3, [&] { onefile::sync(db, d, links, onefile::Side::Drawing); });
  std::printf("2D %s opened in 3D, %d of them\n", what, n);
  line("to make them", ms, "ms");
  line("memory, each", each, "KB");
  line("going over them again with nothing changed", again, "ms");
#ifdef __GLIBC__
  limit("memory in 3D for one, in KB", each, most);
#else
  (void)most;
#endif
}
void switching(const std::function<int(double, int)>& of) {
  using namespace ak::draft;
  shown("lines", of(100000, 5000), [](int i, P2 p) { return makeLine(p, p + P2{500, 100.0 + i % 7}); }, 2.2);
  shown("texts", of(5000, 500), [](int i, P2 p) { return makeText(p, "ROOM " + std::to_string(i % 999) + " / A-12", 250); }, 24);
}

void files(const Document& d, int n) {
  const fs::path dir = fs::temp_directory_path() / "design-studio-speed";
  fs::create_directories(dir);
  auto at = [&](const char* name) { return (dir / name).string(); };
  const double save = best(2, [&] { io::saveAkr(d, at("large.ish")); }), savePlain = best(2, [&] { io::saveAkr(d, at("large.akr")); });
  const double size = double(fs::file_size(dir / "large.ish")) / 1024, sizePlain = double(fs::file_size(dir / "large.akr")) / 1024;
  auto open = [&](const char* name) {
    return best(3, [&] {
      Document e;
      io::loadAkr(e, at(name));
    });
  };
  const double read = open("large.ish"), readPlain = open("large.akr");
  line(".ish file, each", size / n, "KB");
  line("the same as plain text (.akr), each", sizePlain / n, "KB");
  line("save .ish", save, "ms");
  line("save plain", savePlain, "ms");
  line("open .ish", read, "ms");
  line("open plain", readPlain, "ms");
  limit(".ish against plain text, size", size / sizePlain, 0.25);
  limit(".ish against plain text, opening", read / readPlain, 1.4);
  std::error_code ec;
  fs::remove_all(dir, ec);
}

void step(int n) {
  std::printf("STEP, %d and %d different beams\n", n / 3, n);
  Document few, many;
  beams(few, n / 3), beams(many, n);
  const std::string to = (fs::temp_directory_path() / "design-studio-speed.step").string();
  const double a = best(2, [&] { io::exportStep(few, to, {}); }), b = best(1, [&] { io::exportStep(many, to, {}); });
  line("write the fewer", a, "ms");
  line("write three times as many", b, "ms");
  limit("three times the objects, times as long", b / a, 5);
  std::error_code ec;
  fs::remove(to, ec);
}

// Walls with three openings and no two alike: kept as numbers, against the exact solids with their triangles.
TopoDS_Shape wall(int i) {
  TopTools_ListOfShape whole, holes;
  whole.Append(BRepPrimAPI_MakeBox(6000 + i, 200, 3000).Shape());
  for (int k = 0; k < 3; ++k) holes.Append(BRepPrimAPI_MakeBox(gp_Pnt(500 + 1900 * k, -10, k == 1 ? -10 : 900), 1000, 220, 1200).Shape());
  BRepAlgoAPI_Cut cut;
  cut.SetArguments(whole), cut.SetTools(holes);
  cut.Build();
  return TopExp_Explorer(cut.Shape(), TopAbs_SOLID).Current();
}
void walls(int n) {
  std::printf("%d walls with 3 openings, all different\n", n);
  std::vector<TopoDS_Shape> made;
  for (int i = 0; i < n; ++i) made.push_back(BRepBuilderAPI_Copy(wall(i).Moved(spot(i)), true, false).Shape());
  Shape::rest(0);
  double before = heapKB();
  {
    std::vector<TopoDS_Shape> exact;
    for (auto& s : made) exact.push_back(BRepBuilderAPI_Copy(s, true, false).Shape());
    Watch w;
    for (auto& s : exact) meshForDisplay(s);
    line("exact solids, triangles made", w.ms(), "ms");
    const double each = (heapKB() - before) / n;
    line("their memory, each", each, "KB");
    std::vector<Shape> light;
    before = heapKB();
    Watch k;
    for (auto& s : made) light.emplace_back(s), light.back().settle(true);
    line("kept as numbers", k.ms(), "ms");
    const double small = (heapKB() - before) / n;
    line("memory, each", small, "KB");
    Watch t;
    std::size_t triangles = 0;
    for (auto& s : light) triangles += tessellate(s).triangleCount();
    line("their triangles, lines and points", t.ms(), "ms");
    Watch m;
    for (auto& s : light) triangles += s.fresh().IsNull();
    line("all exact solids made again", m.ms(), "ms");
#ifdef __GLIBC__
    limit("numbers against the exact solid, memory", small / each, 0.1);
#endif
    if (!triangles) ++failures;
  }
}

#ifdef AKRITI_SPEED_RENDER
struct Screen {
  double sync = 0, memory = 0, picture = 0, close = 0, closeAll = 0;
};
Screen screen(render::Gpu& gpu, const Document& d) {
  using namespace ak::render;
  Screen s;
  const double before = heapKB();
  SceneCache cache(gpu);
  Watch w;
  cache.sync(d);
  s.sync = w.ms(), s.memory = heapKB() - before;
  ViewportRenderer view(gpu, cache);
  view.resize(1280, 800);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  cam.zoomExtents(d.boundingBox(), 1.6);
  DisplayOptions opt;
  view.render(d, cam, opt), gpu.waitIdle();
  s.picture = 1e300;
  for (int i = 0; i < 5; ++i) {
    cam.yawDeg += 3;
    Watch p;
    view.render(d, cam, opt);
    s.picture = std::min(s.picture, p.ms());
    gpu.waitIdle();
  }
  // Close up on one corner, waiting for the graphics to finish: most of the model is beside the picture.
  Camera close = cam;
  const BBox all = d.boundingBox();
  close.target = all.min + (all.max - all.min) * 0.05;
  close.distance *= 0.05, close.orthoHeight *= 0.05;
  for (bool cull : {false, true}) {
    opt.cull = cull;
    double t = 1e300;
    for (int i = 0; i < 4; ++i) {
      close.yawDeg += 1;
      Watch p;
      view.render(d, close, opt), gpu.waitIdle();
      t = std::min(t, p.ms());
    }
    (cull ? s.close : s.closeAll) = t;
  }
  line("one picture close up, all drawn", s.closeAll, "ms");
  line("the same without what is beside it", s.close, "ms");
  std::printf("  %zu of %zu shapes on the screen are shared\n", cache.sharing(), cache.entries().size());
  return s;
}
void repeated(render::Gpu& gpu, int n) {
  std::printf("One beam repeated %d times as a block\n", n);
  auto make = [&](Document& d, int k) {
    Object o;
    o.shape = beam(6000);
    const int id = blocks::define(d, "Beam", {o}, Plane{});
    d.begin("Make");
    for (int i = 0; i < k; ++i) d.add(blocks::use(d, id, blocks::Matrix{1, 0, 0, (i % 100) * 600.0, 0, 1, 0, (i / 100) * 600.0, 0, 0, 1, 0}));
    d.commit(), d.clearUndo();
  };
  Document few, many;
  make(few, n / 2), make(many, n);
  const Screen a = screen(gpu, few), b = screen(gpu, many);
  line("made ready for the screen", b.sync, "ms");
  line("memory for the screen, each", b.memory / n, "KB");
  line("our part of one turned picture", b.picture, "ms");
#ifdef __GLIBC__
  limit("memory for one more, in KB", (b.memory - a.memory) / (n - n / 2), 24);
#else
  (void)a;
#endif
}
#endif

}  // namespace

int main(int argc, char** argv) {
  double size = 1;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--check") checking = true, size = 0.1;
    else size = std::max(0.01, std::atof(argv[i]));
  }
  Message::DefaultMessenger()->RemovePrinters(STANDARD_TYPE(Message_Printer));   // OpenCASCADE's own words would bury the figures
  auto of = [&](double n, int least) { return std::max(least, int(n * size)); };
  drawing(of(300000, 30000));
  switching(of);
  const int n = of(300, 40);
  Document d;
  Watch made;
  beams(d, n);
  std::printf("3D, %d beams with 16 holes, all different\n", n);
  line("made", made.ms(), "ms");
#ifdef AKRITI_SPEED_RENDER
  std::unique_ptr<render::Gpu> gpu;
  try {
    gpu = std::make_unique<render::Gpu>();
  } catch (const std::exception& e) {
    std::printf("  no graphics here (%s), so nothing about the screen\n", e.what());
  }
  if (gpu) {
    const Screen s = screen(*gpu, d);
    line("made ready for the screen", s.sync, "ms");
    line("memory for the screen, each, triangles in the shape too", s.memory / n, "KB");
    line("our part of one turned picture", s.picture, "ms");
#ifdef __GLIBC__
    if (checking) {
      Document more;
      beams(more, 2 * n);
      limit("memory for the screen for one more, in KB", (screen(*gpu, more).memory - s.memory) / n, 420);
    }
#endif
  } else
#endif
    for (auto id : d.objectIds()) meshForDisplay(d.get(id)->shape);
  files(d, n);
  walls(of(2000, 300));
  step(of(300, 90));
#ifdef AKRITI_SPEED_RENDER
  if (gpu) {
    repeated(*gpu, of(2000, 300));
    Document boxes;
    const int k = of(20000, 2000);
    boxes.begin("Make");
    for (int i = 0; i < k; ++i) boxes.addShape(BRepPrimAPI_MakeBox(200 + i * 0.01, 300, 400).Shape().Moved(spot(i)));
    boxes.commit(), boxes.clearUndo();
    Shape::rest(0);
    std::printf("%d boxes, all different\n", k);
    const Screen s = screen(*gpu, boxes);
    line("made ready for the screen", s.sync, "ms");
    line("memory for the screen, each, triangles in the shape too", s.memory / k, "KB");
    line("our part of one turned picture", s.picture, "ms");
  }
#endif
  if (checking) std::printf("%s\n", failures ? "Something got slow or large." : "All within limits.");
  return failures ? 1 : 0;
}
