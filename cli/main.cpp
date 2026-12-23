// akriti-cli: run Akriti without a window.
//
//   akriti-cli run commands.txt [-o out.3dm]     run typed commands, one per line
//   akriti-cli exec "Box 0,0 10,10 10" ... [-o out.step]
//   akriti-cli convert in.3dm out.step           convert between formats
//   akriti-cli info file.3dm                     list what is in a file
//   akriti-cli script file.py [-o out.akr]        run a Python script (when built with Python)
//   akriti-cli snapshot in.akr out.png [view]     draw a picture (when built with the renderer)
//   akriti-cli render in.akr out.png [view]       a picture made by following light, without a graphics card
#include <akriti/leave.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/version.hpp>

#if AKRITI_HAVE_RENDER
#include <akriti/render/detail.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/render/raytrace.hpp>
#endif
#if AKRITI_HAVE_PYTHON
#include <akriti/python.hpp>
#endif

#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace ak;

static int usage() {
  std::cout << buildInfo() << "\n\n"
            << "usage:\n"
               "  akriti-cli run <commands.txt> [-o <out>]\n"
               "  akriti-cli exec \"<command line>\" [\"<command line>\" ...] [-o <out>]\n"
               "  akriti-cli convert <in> <out>\n"
               "  akriti-cli info <file>\n"
               "  akriti-cli commands\n"
#if AKRITI_HAVE_PYTHON
               "  akriti-cli script <file.py> [-i <in>] [-o <out>]\n"
#endif
#if AKRITI_HAVE_RENDER
               "  akriti-cli snapshot <in> <out.png> [Top|Front|Right|Perspective] [width height] [Rendered]\n"
               "  akriti-cli render <in> <out.png> [Top|Front|Right|Perspective] [width height] [passes]\n"
#endif
               "\nformats in: ";
  for (auto& e : io::importExtensions()) std::cout << e << ' ';
  std::cout << "\nformats out: ";
  for (auto& e : io::exportExtensions()) std::cout << e << ' ';
  std::cout << "\n";
  return 2;
}

static void printInfo(const Document& d) {
  std::cout << d.summary() << "\n";
  for (auto& l : d.state().layers) std::cout << "  layer " << l.name << " " << l.color.toHex() << "\n";
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    std::cout << "  #" << id << " " << geomKindName(o->kind());
    if (!o->name.empty()) std::cout << " \"" << o->name << "\"";
    std::cout << " on " << (d.layer(o->layer) ? d.layer(o->layer)->name : "?") << ": " << geom::describe(o->shape) << "\n";
  }
}

static bool runLines(Document& d, const std::vector<std::string>& lines) {
  int n = 0;
  for (auto& raw : lines) {
    ++n;
    std::string line = raw;
    auto hash = line.find("//");
    if (hash != std::string::npos) line = line.substr(0, hash);
    if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
    try {
      CommandSession::runLine(d, line, Plane::worldXY(), [](const std::string& m) { std::cout << m << "\n"; });
    } catch (const std::exception& e) {
      std::cerr << "line " << n << ": " << e.what() << "\n";
      return false;
    }
  }
  return true;
}

#if AKRITI_HAVE_RENDER
// Shaded details of layouts need a graphics card; start one only when a page has such a detail.
static void readyToPrint(const Document& d) {
  static std::unique_ptr<render::Gpu> gpu;
  if (gpu) return;
  for (auto& [id, o] : d.state().objects)
    if (o->detail && (o->detail->display == "Shaded" || o->detail->display == "Ghosted" || o->detail->display == "Rendered")) {
      try {
        gpu = std::make_unique<render::Gpu>();
        render::printDetailsWith(*gpu);
      } catch (const std::exception& e) {
        std::cerr << "shaded details print as lines: " << e.what() << "\n";
      }
      return;
    }
}
#else
static void readyToPrint(const Document&) {}
#endif

static int run(int argc, char** argv) {
  std::vector<std::string> a(argv + 1, argv + argc);
  if (a.empty()) return usage();
  std::string out, in;
  for (std::size_t i = 0; i + 1 < a.size(); ++i) {
    if (a[i] == "-o") out = a[i + 1], a.erase(a.begin() + i, a.begin() + i + 2), --i;
    else if (a[i] == "-i") in = a[i + 1], a.erase(a.begin() + i, a.begin() + i + 2), --i;
  }
  const std::string cmd = a[0];
  Document d;
  try {
    if (!in.empty()) io::importFile(d, in);
    if (cmd == "commands") {
      const bool table = a.size() >= 2 && a[1] == "table";  // for the scripts in tools/
      for (auto* c : CommandRegistry::instance().all()) {
        if (table) {
          std::string al;
          for (auto& s : c->aliases) al += (al.empty() ? "" : ", ") + s;
          std::cout << c->name << "\t" << al << "\t" << c->group << "\t" << personaName(c->persona) << "\t" << c->help << "\n";
          continue;
        }
        std::cout << c->name << "  [" << c->group << ", " << personaName(c->persona) << "]  " << c->help << "\n";
      }
      return 0;
    }
    if (cmd == "info" && a.size() >= 2) {
      auto r = io::importFile(d, a[1]);
      for (auto& w : r.warnings) std::cout << "warning: " << w << "\n";
      printInfo(d);
      return 0;
    }
    if (cmd == "convert" && a.size() >= 3) {
      auto r = io::importFile(d, a[1]);
      for (auto& w : r.warnings) std::cout << "warning: " << w << "\n";
      io::exportFile(d, a[2]);
      std::cout << "wrote " << a[2] << " (" << r.summary() << ")\n";
      return 0;
    }
    if (cmd == "run" && a.size() >= 2) {
      std::ifstream f(a[1]);
      if (!f) throw std::runtime_error("cannot open " + a[1]);
      std::vector<std::string> lines;
      for (std::string l; std::getline(f, l);) lines.push_back(l);
      if (!runLines(d, lines)) return 1;
    } else if (cmd == "exec" && a.size() >= 2) {
      if (!runLines(d, {a.begin() + 1, a.end()})) return 1;
#if AKRITI_HAVE_PYTHON
    } else if (cmd == "script" && a.size() >= 2) {
      py::ScriptHost host(d);
      auto r = host.runFile(a[1]);
      std::cout << r.output;
      if (!r.ok) {
        std::cerr << r.error << "\n";
        return 1;
      }
#endif
#if AKRITI_HAVE_RENDER
    } else if (cmd == "snapshot" && a.size() >= 3) {
      io::importFile(d, a[1]);
      std::string view = a.size() >= 4 ? a[3] : "Perspective";
      int w = a.size() >= 6 ? std::stoi(a[4]) : 1280, h = a.size() >= 6 ? std::stoi(a[5]) : 800;
      render::DisplayOptions look;
      look.rendered = a.size() >= 7 && a[6] == "Rendered";
      render::snapshot(d, a[2], view, w, h, look);
      std::cout << "wrote " << a[2] << "\n";
      return 0;
    } else if (cmd == "render" && a.size() >= 3) {
      io::importFile(d, a[1]);
      const auto t0 = std::chrono::steady_clock::now();
      auto set = lighting::settings(d);
      const int w = a.size() >= 6 ? std::stoi(a[4]) : set.width ? set.width : 1280, h = a.size() >= 6 ? std::stoi(a[5]) : set.height ? set.height : 800;
      if (a.size() >= 7) set.passes = std::max(1, std::stoi(a[6]));
      render::Camera cam;
      cam.kind = render::viewFromName(a.size() >= 4 ? a[3] : "Perspective");
      BBox b;
      for (auto id : d.objectIds())
        if (auto o = d.get(id); !o->light) b.add(geom::boundingBox(o->shape));
      cam.zoomExtents(b, double(w) / h);
      if (!render::writePng(a[2], render::rayPicture(d, cam, w, h, set), w, h)) throw std::runtime_error("could not write " + a[2]);
      std::cout << "wrote " << a[2] << " in " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s\n";
      return 0;
#endif
    } else {
      return usage();
    }
    printInfo(d);
    if (!out.empty()) {
      readyToPrint(d);
      io::exportFile(d, out);
      std::cout << "wrote " << out << "\n";
    }
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}

#if AKRITI_CLI_IN_APP
int akritiCli(int argc, char** argv) { return run(argc, argv); }  // from akriti.exe --cli
#else
int main(int argc, char** argv) { ak::leave(run(argc, argv)); }
#endif
