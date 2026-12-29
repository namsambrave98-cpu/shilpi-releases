// Heavy work that the person can stop with Esc.
//
// The window installs a runner (app/src/busy.cpp): it runs the work on another thread and
// meanwhile keeps the window answering. Without one (command line, tests) work runs where it is.
//
// Stopping is cooperative. Our own loops call check(); OpenCASCADE is handed a Progress range
// and looks at it between steps. Whatever the kernel does with a stop (an error, a fallback, or
// finishing all the same), run() throws Cancelled afterwards, and the caller rolls the model back.
#pragma once

#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressRange.hxx>

#include <atomic>
#include <functional>
#include <string>

namespace ak::work {

// Deliberately not a std::exception: "catch (const std::exception&) and try another way" must
// not take a stop for a failure.
struct Cancelled {};

class Job {
 public:
  void cancel() { cancelled_ = true; }
  bool cancelled() const { return cancelled_; }

 private:
  std::atomic<bool> cancelled_{false};
};

// The job this thread is working on; null on any other thread.
Job* current();
bool cancelled();
// Throws Cancelled once a stop was asked for. Never call it inside a thread of your own: an
// exception there ends the program. Test current()->cancelled() there and check() after the join.
void check();

// For one OpenCASCADE call: alg.Build(work::Progress().range());
class Progress {
 public:
  Progress();
  Message_ProgressRange range();

 private:
  opencascade::handle<Message_ProgressIndicator> indicator_;
};

enum class Stop { Allowed, No };  // No: saving and the like, which must not be left half done

// Runs `fn` on another thread and returns when it has ended. `job` is what Esc cancels.
using Runner = std::function<void(const std::string& what, Job& job, Stop stop, const std::function<void()>& fn)>;
void setRunner(Runner runner);
bool interactive();  // a runner is installed

// Runs `fn` as one piece of work. Exceptions come through. Inside another piece of work it is
// simply part of that one.
void run(const std::string& what, const std::function<void()>& fn, Stop stop = Stop::Allowed);

// Runs `fn` on this thread, one of our own beside the window, as `job`: check() and Progress look at that one.
// Returns false when it was stopped.
bool aside(Job& job, const std::function<void()>& fn);

// How many pieces of work were stopped so far: a list of commands ends when this changes.
unsigned stops();

}  // namespace ak::work
