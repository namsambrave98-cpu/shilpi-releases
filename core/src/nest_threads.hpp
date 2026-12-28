// Inside the nester only: work on several threads where an error on any of them reaches the caller.
// An error that leaves a thread by itself would end the program.
#pragma once

#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace ak::nest {

class FirstError {
 public:
  // Runs f and keeps what it throws, if nothing was thrown before.
  template <class F>
  void guard(F&& f) noexcept {
    try {
      f();
    } catch (...) {
      std::lock_guard<std::mutex> l(m_);
      if (!first_) first_ = std::current_exception();
      failed_ = true;
    }
  }
  bool failed() const { return failed_; }
  void rethrow() {                              // when all threads are done; it is forgotten then
    std::exception_ptr e;
    {
      std::lock_guard<std::mutex> l(m_);
      std::swap(e, first_);
      failed_ = false;
    }
    if (e) std::rethrow_exception(e);
  }

 private:
  std::mutex m_;
  std::exception_ptr first_;
  std::atomic<bool> failed_{false};
};

// f(0) here and f(1) .. f(n - 1) on threads of their own. The first error comes out once all have ended;
// `failed` is set meanwhile, so that the others can leave off early.
template <class F>
void onThreads(std::size_t n, F&& f, std::atomic<bool>* failed = nullptr) {
  FirstError error;
  auto one = [&](std::size_t i) {
    error.guard([&] { f(i); });
    if (failed && error.failed()) *failed = true;
  };
  std::vector<std::thread> t;
  error.guard([&] {
    t.reserve(n);
    for (std::size_t i = 1; i < n; ++i) t.emplace_back(one, i);
  });
  if (error.failed() && failed) *failed = true;
  if (t.size() + 1 >= n) one(0);                // else a thread could not be had
  for (std::thread& x : t) x.join();
  error.rethrow();
}

}  // namespace ak::nest
