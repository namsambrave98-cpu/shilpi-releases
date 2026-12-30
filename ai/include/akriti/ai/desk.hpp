// The app's side of the AI connection: listens for helper programs, keeps calls in
// order, puts questions to the person and runs the tools. The app calls pump() on its
// main thread every frame; only the listening itself happens in the background.
#pragma once

#include <akriti/ai/gate.hpp>
#include <akriti/ai/pipe.hpp>
#include <akriti/ai/toolbox.hpp>

#include <atomic>
#include <deque>
#include <functional>
#include <list>
#include <mutex>
#include <set>
#include <string>

namespace ak::ai {

class Desk {
 public:
  explicit Desk(Host& host) : host_(host), box_(host) {}
  ~Desk() { stop(); }

  // Set before start().
  std::function<std::string()> busy;  // what the person is in the middle of; empty = free
  std::function<std::string()> busyBehind;  // what keeps even another file waiting; not set: the same as busy
  std::function<void()> wake;         // from a background thread: a call has arrived
  double patience = 45;               // seconds an outside app is kept waiting; many give up after 60

  bool start(const std::string& channel = kChannel);
  void stop();
  bool running() const { return server_.running(); }
  std::string error() const { return server_.error(); }

  void pump(double now);
  // What other programs see when several Akriti windows are open.
  void setWindow(const std::string& title, double secondsSinceUsed);

  // A call from inside the app (the AI panel). `done` runs on the main thread, maybe at once.
  using Done = std::function<void(const json& mcpResult)>;
  std::uint64_t submit(const Caller& c, const std::string& tool, const json& args, Done done);
  void cancel(std::uint64_t id);

  Gate& gate() { return gate_; }
  ToolBox& tools() { return box_; }

  struct Activity {
    double time = 0;
    std::string who, what;
    bool failed = false;
  };
  const std::deque<Activity>& activity() const { return activity_; }
  std::uint64_t activityCount() const { return said_; }  // ever, not only what is kept
  std::vector<std::string> connected() const;  // one for each connection that is allowed and at work, with its file
  bool waiting() const { return !queue_.empty(); }

 private:
  struct Call {
    std::uint64_t id = 0;
    std::uint64_t peer = 0;   // 0: from inside the app
    json linkId;
    Caller caller;
    std::string tool;
    json args;
    std::uint64_t at = 0;     // the file it is for; 0: the one on the screen
    Done done;
    double since = -1;
    std::vector<FileUse> wants;          // files its script asked for; the person is asked, then it runs again
  };
  void onLine(const pipe::Peer& p, const std::string& line);
  void finish(Call& c, const json& result);
  // True when the call is over.
  bool step(Call& c, double now);
  void say(const Call& c, const std::string& what, bool failed, double now);

  json filesHere(const Call& c) const;
  json filesOpen() const;
  void remember();   // what onLine() may answer while the main thread is at work
  double sinceUsed() const;

  Host& host_;
  ToolBox box_;
  Gate gate_;
  pipe::Server server_;
  std::list<Call> queue_;
  std::uint64_t next_ = 1;
  std::deque<Activity> activity_;
  std::uint64_t said_ = 0;
  std::map<std::uint64_t, std::pair<std::string, std::uint64_t>> live_;  // peers that have used a tool: their title and file

  mutable std::mutex m_;  // guards what the background threads touch
  std::vector<Call> incoming_;
  std::vector<std::pair<std::uint64_t, json>> cancelled_;
  std::vector<std::uint64_t> closed_;
  std::string window_;
  double sinceUsed_ = 0;
  json known_ = json::array();         // the open files, as of the last turn
  bool everyone_ = false;              // no app has to be allowed, and none was refused
  std::set<std::uint64_t> welcome_;    // peers that were allowed
};

}  // namespace ak::ai
