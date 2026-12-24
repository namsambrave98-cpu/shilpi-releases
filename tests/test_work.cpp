// Stopping heavy work: a stopped command leaves the model exactly as it was.
#include <akriti/commands.hpp>
#include <akriti/history.hpp>
#include <akriti/io.hpp>
#include <akriti/work.hpp>

#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>

#include <doctest.h>

#include <stdexcept>
#include <sstream>
#include <string>
#include <thread>

using namespace ak;

namespace {

// Stands in for the window: the work runs on another thread, and Esc is "pressed" before it
// starts or after it has ended.
struct Window {
  enum Esc { Never, Before, After } esc = Never;
  int runs = 0;
  Window() {
    work::setRunner([this](const std::string&, work::Job& job, work::Stop, const std::function<void()>& fn) {
      ++runs;
      if (esc == Before) job.cancel();
      std::thread t(fn);
      t.join();
      if (esc == After) job.cancel();
    });
  }
  ~Window() { work::setRunner({}); }
};

CommandSession::Status go(CommandSession& s, const std::string& line) {
  auto st = s.start(line);
  if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
  return st;
}

// The exact geometry and names of every object, tolerances and all. The triangles the views keep
// with the shapes are left out: they are a cache, and meshing a result also adds to the edges it
// shares with its inputs, which clears their "checked" flag (the lines of seven 0s and 1s).
std::string written(const Document& doc) {
  std::ostringstream out;
  for (auto id : doc.objectIds()) {
    const ObjectPtr o = doc.get(id);
    out << "object " << id << " layer " << o->layer << ' ' << o->name << '\n';
    for (const auto& n : o->names.faces) out << n << ' ';
    std::stringstream shape;
    BRepTools::Write(o->shape, shape, false, false, TopTools_FormatVersion_CURRENT);
    for (std::string line; std::getline(shape, line);)
      if (line.size() != 7 || line.find_first_not_of("01") != std::string::npos) out << line << '\n';
  }
  return out.str();
}

}  // namespace

TEST_CASE("a command runs the same beside the window as on its own") {
  Window w;
  Document doc;
  CommandSession s(doc);
  CHECK(go(s, "Box 0,0,0 10,10,0 10") == CommandSession::Status::Done);
  CHECK(go(s, "Box 5,5,5 15,15,5 10") == CommandSession::Status::Done);
  doc.selectOnly({});
  CHECK(go(s, "BooleanUnion all") == CommandSession::Status::Done);
  CHECK(doc.objectCount() == 1);
  CHECK(w.runs == 3);
}

TEST_CASE("Esc leaves the model, the undo list and history as they were") {
  Document doc;
  CommandSession::runLine(doc, "Box 0,0,0 10,10,0 10");
  CommandSession::runLine(doc, "Box 5,5,5 15,15,5 10");
  const auto ids = doc.objectIds();
  const auto before = written(doc);
  const std::string undo = doc.undoLabel();
  for (auto when : {Window::Before, Window::After}) {
    CAPTURE(int(when));
    Window w;
    w.esc = when;
    std::string said;
    CommandSession s(doc, [&](const std::string& m) { said = m; });
    for (const char* line : {"BooleanUnion all", "BooleanDifference #1 enter #2", "Box 20,0,0 30,10,0 10", "Move #1 0,0,0 100,0,0"}) {
      CAPTURE(std::string(line));
      doc.clearSelection();
      const unsigned stops = work::stops();
      CHECK(go(s, line) == CommandSession::Status::Cancelled);
      CHECK(work::stops() == stops + 1);
      CHECK(said.find("as it was before") != std::string::npos);
      CHECK(doc.objectIds() == ids);
      const std::string now = written(doc);
      CHECK(now == before);
      CHECK(doc.undoLabel() == undo);
      CHECK_FALSE(doc.inTransaction());
      for (auto id : ids) CHECK(BRepCheck_Analyzer(doc.get(id)->shape).IsValid());
    }
  }
  // Nothing is left over: the next command works.
  Window w;
  CommandSession s(doc);
  CHECK(go(s, "BooleanUnion all") == CommandSession::Status::Done);
  CHECK(doc.objectCount() == 1);
}

TEST_CASE("a stopped piece of work throws Cancelled, whatever it did meanwhile") {
  Window w;
  w.esc = Window::Before;
  CHECK_THROWS_AS(work::run("x", [] {}), work::Cancelled);
  CHECK_THROWS_AS(work::run("x", [] { throw std::runtime_error("the kernel gave up"); }), work::Cancelled);
  // Code that tries another way after a failure must not take a stop for one.
  CHECK_THROWS_AS(work::run("x", [] {
    try {
      work::check();
    } catch (const std::exception&) {
    }
  }), work::Cancelled);
  CHECK_NOTHROW(work::run("saving", [] { work::Job* job = work::current(); CHECK(job); }, work::Stop::No));
}

TEST_CASE("failures come through from the other thread") {
  Window w;
  CHECK_THROWS_AS(work::run("x", [] { throw std::runtime_error("no"); }), std::runtime_error);
  CHECK_FALSE(work::cancelled());
}
