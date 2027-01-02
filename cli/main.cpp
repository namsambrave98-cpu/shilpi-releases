// akriti-cli: run Akriti without a window.
//
//   akriti-cli script job.js [-i in.akr] [-o out.akr] [-o plan.dxf] [-o view.png] [-- words]
//                                                run a script: 3D, 2D, BIM, pages and nodes
//   akriti-cli eval "cad.Box([0,0,0],[60,40],2)" -o out.step
//   akriti-cli draft "line 0,0 100,0" -i a.dwg -o b.dwg   2D command lines as they are typed
//   akriti-cli help [words]                      what a script can use; with words, commands and their arguments
//   akriti-cli model file.akr                    what is in a file, as JSON
//   akriti-cli see file.dwg out.png [view]       a picture: perspective, top ..., draft, page:NAME
//   akriti-cli run commands.txt [-o out.3dm]     run typed commands, one per line
//   akriti-cli exec "Box 0,0 10,10 10" ... [-o out.step]
//   akriti-cli batch job.js *.3dm [--to step] [--out folder] [--jobs 4] [--dry-run]
//                                                one script over many files, several at once
//   akriti-cli serve [--files folder ...]        stay open on one file and take tool calls, a line each
//   akriti-cli convert in.3dm out.step           convert between formats
//   akriti-cli info file.3dm                     list what is in a file
//   akriti-cli script file.py [-o out.akr]        run a Python script (when built with Python)
//   --live with script, eval, model and see      work in the Akriti window that is open
//   akriti-cli snapshot in.akr out.png [view]     draw a picture (when built with the renderer)
//   akriti-cli render in.akr out.png [view]       a picture made by following light, without a graphics card
#include "script.hpp"

#include <akriti/ai/batch.hpp>
#include <akriti/ai/child.hpp>
#include <akriti/ai/serve.hpp>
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

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace ak;

static int usage() {
  std::cout << buildInfo() << "\n\n"
            << "usage:\n"
               "  " AK_APP_SLUG "-cli script <job.js | -> [-i <in>] [-o <out> ...] [--view <view>] [--json] [-- words]\n"
               "  " AK_APP_SLUG "-cli eval \"<JavaScript>\" [the same]\n"
               "  " AK_APP_SLUG "-cli draft \"<2D command line>\" ... [the same]     as typed: \"line 0,0 100,0\"\n"
               "      --in-place: -o may be the file from -i; the old one stays as .bak\n"
               "  " AK_APP_SLUG "-cli steel <verb> ...        steel models: check, number, drawings, nc, dxf, report, components\n"
               "  " AK_APP_SLUG "-cli help [words]           what a script can use, or commands by words\n"
               "  " AK_APP_SLUG "-cli model <file>           what is in a file, as JSON\n"
               "  " AK_APP_SLUG "-cli see <file> <out.png> [view]\n"
               "      view: perspective, top, front, right, back, left, bottom, draft (the 2D drawing) or page:NAME\n"
               "      --live instead of a file: work in the " AK_APP_NAME " window that is open\n\n"
               "  " AK_APP_SLUG "-cli batch <job.js> <files...> [--to <ending>]... [--out <folder>] [--jobs <n>]\n"
               "      [--keep-going] [--overwrite] [--dry-run] [--view <view>] [--json] [-- words]\n"
               "      one script over many files, each on its own; names may hold * and ?\n"
               "  " AK_APP_SLUG "-cli serve [-i <file>] [--files <folder>... | --all-files] [--read-only] [--seconds <n>]\n"
               "      stay open and take tool calls as JSON lines (what a headless slot of " AK_APP_SLUG "-mcp runs)\n\n"
               "  " AK_APP_SLUG "-cli run <commands.txt> [-o <out>]\n"
               "  " AK_APP_SLUG "-cli exec \"<command line>\" [\"<command line>\" ...] [-o <out>]\n"
               "  " AK_APP_SLUG "-cli convert <in> <out>\n"
               "  " AK_APP_SLUG "-cli info <file>\n"
               "  " AK_APP_SLUG "-cli commands\n"
#if AKRITI_HAVE_PYTHON
               "  " AK_APP_SLUG "-cli script <file.py> [-i <in>] [-o <out>]\n"
#endif
#if AKRITI_HAVE_RENDER
               "  " AK_APP_SLUG "-cli snapshot <in> <out.png> [Top|Front|Right|Perspective] [width height] [Rendered]\n"
               "  " AK_APP_SLUG "-cli render <in> <out.png> [Top|Front|Right|Perspective] [width height] [passes]\n"
#endif
               "\nformats in: ";
  for (auto& e : io::importExtensions()) std::cout << e << ' ';
  std::cout << "dwg dxf akd\nformats out: ";
  for (auto& e : io::exportExtensions()) std::cout << e << ' ';
  std::cout << "ifc dwg akd png\n";
  return 2;
}

static void printInfo(ai::Headless& h) {
  const Document& d = h.doc();
  std::cout << d.summary() << "\n";
  for (auto& l : d.state().layers) std::cout << "  layer " << l.name << " " << l.color.toHex() << "\n";
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    std::cout << "  #" << id << " " << geomKindName(o->kind());
    if (!o->name.empty()) std::cout << " \"" << o->name << "\"";
    std::cout << " on " << (d.layer(o->layer) ? d.layer(o->layer)->name : "?") << ": " << geom::describe(o->shape) << "\n";
  }
  std::vector<std::string> spaces{""};
  for (auto& l : h.drawing()->tables().layouts) spaces.push_back(l.name);
  for (auto& sp : spaces)
    if (const std::size_t n = h.drawing()->orderOf(sp).size()) std::cout << "  2D " << (sp.empty() ? "drawing" : "layout " + sp) << ": " << n << (n == 1 ? " object\n" : " objects\n");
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
      Shape::rest();  // between two commands nothing refers to a shape
    } catch (const std::exception& e) {
      std::cerr << "line " << n << ": " << e.what() << "\n";
      return false;
    }
  }
  return true;
}

// One script over many files. `a` is what was typed from "batch" on.
static int runBatchCommand(const std::vector<std::string>& a, ai::BatchOptions b) {
  std::vector<std::string> plain;
  for (std::size_t i = 1; i < a.size(); ++i) {
    auto value = [&]() -> const std::string& {
      if (i + 1 >= a.size()) throw std::runtime_error(a[i] + " needs a value");
      return a[++i];
    };
    if (a[i] == "--to") b.to.push_back(value());
    else if (a[i] == "--out") b.out = value();
    else if (a[i] == "--jobs") {
      const std::string& n = value();
      if (n.empty() || n.size() > 2 || n.find_first_not_of("0123456789") != std::string::npos || std::stoi(n) < 1)
        throw std::runtime_error("--jobs takes a number from 1");
      b.jobs = std::stoi(n);
    } else if (a[i] == "--keep-going") b.keepGoing = true;
    else if (a[i] == "--overwrite") b.overwrite = true;
    else if (a[i] == "--dry-run") b.dryRun = true;
    else if (a[i].rfind("--", 0) == 0) throw std::runtime_error("batch has no option " + a[i]);
    else plain.push_back(a[i]);
  }
  if (plain.size() < 2) return usage();
  b.script = plain[0];
  b.files.assign(plain.begin() + 1, plain.end());
#if AKRITI_CLI_IN_APP
  const std::vector<std::string> before{"--cli"};
#else
  const std::vector<std::string> before;
#endif
  return ai::batch(b, proc::ownProgram(), before, std::cout, std::cerr);
}

// Stays open on one file and answers tool calls, a line each.
static int runServe(const std::vector<std::string>& a, const std::vector<std::string>& in) {
  ai::ServeOptions o;
  double seconds = 120;
  for (std::size_t i = 1; i < a.size(); ++i) {
    if (a[i] == "--files") {
      while (i + 1 < a.size() && a[i + 1].rfind("--", 0) != 0) o.folders.push_back(a[++i]);
    } else if (a[i] == "--all-files") o.everywhere = true;
    else if (a[i] == "--read-only") o.mayChange = false;
    else if (a[i] == "--seconds" && i + 1 < a.size()) seconds = std::stod(a[++i]);
    else throw std::runtime_error("serve has no option " + a[i]);
  }
  ai::Served h;
  cli::setUp(h);
  h.print = {};   // print() comes back in the answers
  h.seconds = seconds;
  for (auto& f : in) h.load(f);
  // Standard output carries the answers only; anything else printed goes with the errors.
  std::ostream out(std::cout.rdbuf());
  std::cout.rdbuf(std::cerr.rdbuf());
  ai::serve(h, o, std::cin, out);
  std::cout.rdbuf(out.rdbuf());
  return 0;
}

static int run(int argc, char** argv) {
  std::vector<std::string> a(argv + 1, argv + argc);
  if (a.empty()) return usage();
  std::vector<std::string> out, in, words;
  std::string view;
  bool live = false, json = false, inPlace = false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    auto take = [&](std::size_t n) { a.erase(a.begin() + std::ptrdiff_t(i), a.begin() + std::ptrdiff_t(i + n)), --i; };
    if (a[i] == "--") {
      words.assign(a.begin() + std::ptrdiff_t(i) + 1, a.end());
      a.resize(i);
      break;
    }
    if (a[i] == "-o" && i + 1 < a.size()) out.push_back(a[i + 1]), take(2);
    else if (a[i] == "-i" && i + 1 < a.size()) in.push_back(a[i + 1]), take(2);
    else if (a[i] == "--view" && i + 1 < a.size()) view = a[i + 1], take(2);
    else if (a[i] == "--live") live = true, take(1);
    else if (a[i] == "--json") json = true, take(1);
    else if (a[i] == "--in-place") inPlace = true, take(1);
  }
  if (a.empty()) return usage();
  // The file it came from is somebody's work: it is written over only when that was asked for, and the old one stays beside it.
  for (auto& o : out) for (auto& i : in) {
    std::error_code ec;
    const auto path = [](const std::string& p) { return std::filesystem::path(std::u8string(p.begin(), p.end())); };
    if (!std::filesystem::equivalent(path(o), path(i), ec) || ec) continue;
    if (!inPlace) { std::cerr << "error: " << o << " is the file it came from. Give another name, or add --in-place; the old one is then kept as .bak\n"; return 1; }
    auto bak = path(i);
    bak.replace_extension(".bak");
    std::filesystem::copy_file(path(i), bak, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { std::cerr << "error: the old file could not be kept beside it, so nothing was done\n"; return 1; }
  }
  const std::string cmd = a[0];
  try {
    if (cmd == "steel") {
      if (live || !in.empty()) throw std::runtime_error("steel takes the model file as a word, without -i or --live");
      return cli::steel(a, out, json, inPlace);
    }
    if (cmd == "batch") {
      if (live || !in.empty() || !out.empty()) throw std::runtime_error("batch takes its files as words, and --out and --to for the results");
      ai::BatchOptions b;
      b.view = view, b.words = words, b.json = json;
      return runBatchCommand(a, b);
    }
    if (cmd == "serve") {
      if (live || !out.empty()) throw std::runtime_error("serve works on a file of its own; its scripts save with save(path)");
      return runServe(a, in);
    }
    if (cmd == "help") {
      std::string q;
      for (std::size_t i = 1; i < a.size(); ++i) q += (q.empty() ? "" : " ") + a[i];
      return cli::guide(q);
    }
    if (cmd == "eval" || (cmd == "script" && a.size() >= 2 && !a[1].ends_with(".py"))) {
      if (a.size() < 2) return usage();
      if (a.size() > 2) throw std::runtime_error("unexpected \"" + a[2] + "\"; words for the script go after --");
      return cli::script({cmd == "eval" ? a[1] : cli::readAll(a[1]), cmd == "eval" ? "" : a[1], in, out, words, view, live, json});
    }
    if (cmd == "draft" && a.size() >= 2) {
      // 2D command lines as they are typed; each word group is a line of its own.
      std::string lines;
      for (std::size_t i = 1; i < a.size(); ++i) lines += a[i] == "-" ? cli::readAll("-") : a[i] + "\n";
      return cli::script({"print(draft.type(" + nlohmann::json(lines).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + ").said)", "", in, out, words, view, live, json});
    }
    if (cmd == "model" && (live || a.size() >= 2)) return cli::model(live ? "" : a[1], live);
    if (cmd == "see" && a.size() >= (live ? 2u : 3u)) {
      const std::size_t o = live ? 1 : 2;
      return cli::see(live ? "" : a[1], a.size() > o + 1 ? a[o + 1] : view, a[o], live);
    }
    ai::Headless h;
    cli::setUp(h);
    Document& d = h.doc();
    for (auto& i : in) h.load(i);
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
      h.load(a[1]);
      printInfo(h);
      return 0;
    }
    if (cmd == "convert" && a.size() >= 3) {
      h.load(a[1]);
      cli::write(h, a[2], view);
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
      h.load(a[1]);
      if (view.empty()) view = a.size() >= 4 ? a[3] : "Perspective";
      int w = a.size() >= 6 ? std::stoi(a[4]) : 1280, h = a.size() >= 6 ? std::stoi(a[5]) : 800;
      render::DisplayOptions look;
      look.rendered = a.size() >= 7 && a[6] == "Rendered";
      if (look.rendered) look.renderedEdges = look.waitForTextures = true, look.isocurves = look.look.wires = false, look.fine = 1, look.refine = 15;   // as the program shows it
      render::snapshot(d, a[2], view, w, h, look);
      std::cout << "wrote " << a[2] << "\n";
      return 0;
    } else if (cmd == "render" && a.size() >= 3) {
      h.load(a[1]);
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
    h.prepare();
    printInfo(h);
    for (auto& o : out) cli::write(h, o, view);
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
