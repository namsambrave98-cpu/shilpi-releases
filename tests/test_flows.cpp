// Walks every command that chooses its own prompts through random answers and options, asking for
// the live preview at each step, as the mouse does. Nothing may crash or hang, whatever is given.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <cstdlib>
#include <iostream>
#include <random>

using namespace ak;

TEST_CASE("Every prompt, option and preview holds up to random answers") {
  using St = CommandSession::Status;
  const char* only = std::getenv("AKRITI_FLOW");  // one command, to look into a failure
  const bool traced = std::getenv("AKRITI_FLOW_TRACE") != nullptr;  // each answer as it is given, to find a crash
  // Other answers than usual: std::hash, and so the walk, is different on a Mac.
  const unsigned other = std::getenv("AKRITI_FLOW_SEED") ? unsigned(std::atoi(std::getenv("AKRITI_FLOW_SEED"))) : 0;
  int commands = 0, finished = 0;
  for (auto* def : CommandRegistry::instance().all()) {
    if (!def->next || (only && def->name != only)) continue;
    ++commands;
    std::cerr << "[walk] " << def->name << std::endl;  // so that a crash says which command it was
    int done = 0;
    for (unsigned seed = 0; seed < 14; ++seed) {
      std::mt19937 rng(seed * 7919 + unsigned(std::hash<std::string>{}(def->name) % 1000) + other * 104729);
      auto pick = [&](std::size_t n) { return std::size_t(rng() % n); };
      Document d;
      for (const char* l : {"Box 0,0 40,30 20", "Curve 0,50 40,80 90,50 120,60 enter", "Circle 60,0 15", "Line 0,-20 80,-35",
                            "Plane 100,0 150,40", "Rectangle 0,100 60,130", "Sphere 200,0,0 12", "Text 10,10 hello", "Point 5,5,5", "MeshBox 0,-80 30,-50 20 XFaces=2 YFaces=2 ZFaces=2"}) {
        d.clearSelection();
        try {
          CommandSession::runLine(d, l);
        } catch (const std::exception& e) {
          std::string why = std::string(l) + ": " + e.what();
          FAIL_CHECK(why);
        }
      }
      d.clearSelection();
      CommandSession s(d);
      s.setScripted(true);   // leaves no remembered options behind for the tests after it
      std::string trail = def->name;
      s.start(def->name);
      auto point = [&] { return Vec3{double(int(pick(200)) - 40), double(int(pick(160)) - 40), pick(3) ? 0.0 : double(pick(30))}; };
      int repeats = 0;
      for (int step = 0; step < 30 && s.status() == St::Collecting; ++step) {
        auto* in = s.currentInput();
        if (!in) break;
        s.preview(std::nullopt);
        s.preview(point());
        s.prompt();
        auto opts = s.options();
        if (!opts.empty() && pick(3) == 0) {
          auto& o = opts[pick(opts.size())];
          trail += " [" + o.name + "]";
          if (traced) std::cerr << "flow " << seed << ": " << trail << std::endl;
          s.pressOption(o.name);
          if (s.wantsOptionValue()) s.feedText(std::to_string(1 + pick(4)));
          continue;
        }
        if (in->repeat && ++repeats > 3 && pick(2)) {
          trail += " enter";
          s.enter();
          continue;
        }
        trail += " " + in->key;
        if (traced) std::cerr << "flow " << seed << ": " << trail << std::endl;
        switch (in->kind) {
          case InputKind::Point: s.feedPoint(point()); break;
          case InputKind::Number: s.feedText(std::to_string(int(pick(6)) - (pick(4) ? 0 : 3))); break;
          case InputKind::Choice: s.feedText(in->choices.empty() ? "enter" : in->choices[pick(in->choices.size())]); break;
          case InputKind::Text: s.feedText("abc"); break;
          case InputKind::Objects: {
            std::vector<ObjectId> fit;
            for (auto id : d.objectIds())
              if (!in->filter || in->filter(*d.get(id))) fit.push_back(id);
            if (fit.empty()) {
              s.cancel();
              break;
            }
            std::vector<ObjectId> some{fit[pick(fit.size())]};
            if (in->repeat && pick(2)) some.push_back(fit[pick(fit.size())]);
            s.feedObjects(some);
            if (s.status() == St::Collecting && s.currentInput() == in) s.enter();
            break;
          }
        }
        if (step > 24) s.enter();
      }
      if (s.status() == St::Done) ++done;
      if (only) std::cout << trail << " -> " << int(s.status()) << "\n";
      s.cancel();
    }
    std::cout << std::flush;
    if (done) ++finished;
    else MESSAGE(def->name << " never finished with random answers");
  }
  forgetCommandOptions();  // the random picks must not become later tests' defaults
  MESSAGE(commands << " commands walked, " << finished << " finished at least once");
  CHECK(commands > 0);
  // The random options were remembered: put them away, or the tests that follow start from them.
  forgetRememberedOptions();
  annotation::setTying(true);
}
