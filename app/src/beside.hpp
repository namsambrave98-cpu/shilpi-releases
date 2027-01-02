// Files written beside the window: one after the other, on a thread of their own, while the person goes on
// (see core/include/akriti/later.hpp).
#pragma once

#include <akriti/work.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ak::app {

class Beside {
 public:
  Beside() = default;
  ~Beside();
  Beside(const Beside&) = delete;

  void add(const std::string& what, std::function<std::string()> fn);
  // What is being written, for how long, and how many more wait; nothing when there is none.
  struct Now {
    std::string what;
    int seconds = 0, waiting = 0;
    bool stopping = false;
  };
  std::optional<Now> now() const;
  bool busy() const { return now().has_value(); }
  void stop();                          // the one under way and all that wait
  std::vector<std::string> said();      // what to tell, from those that have ended; each once
  bool wait(std::chrono::milliseconds most);  // until all have ended; false when that took longer

 private:
  struct Piece {
    std::string what;
    std::function<std::string()> fn;
    work::Job job;
    std::chrono::steady_clock::time_point began;
  };
  struct Shared {                       // outlives this object should a piece not end
    mutable std::mutex lock;
    std::condition_variable wake;
    std::deque<std::shared_ptr<Piece>> waiting;
    std::shared_ptr<Piece> under;
    std::vector<std::string> said;
    bool started = false, over = false;
  };
  static void loop(std::shared_ptr<Shared> s);
  std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
};

}  // namespace ak::app
