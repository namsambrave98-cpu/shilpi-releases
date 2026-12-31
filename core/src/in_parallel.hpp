// Work on many separate things at once, on as many threads as help.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <system_error>
#include <thread>
#include <vector>

namespace ak {

// f(i) for every i below n. The calling thread works too. The first error comes out when all have ended.
template <class F>
void inParallel(std::size_t n, F&& f) {
  const std::size_t threads = std::min<std::size_t>({n, 8, std::max(1u, std::thread::hardware_concurrency())});
  std::atomic<std::size_t> next{0};
  std::atomic<bool> failed{false};
  std::exception_ptr first;
  auto work = [&] {
    try {
      for (std::size_t i; !failed && (i = next++) < n;) f(i);
    } catch (...) {
      if (!failed.exchange(true)) first = std::current_exception();
    }
  };
  std::vector<std::thread> t;
  try {
    for (std::size_t i = 1; i < threads; ++i) t.emplace_back(work);
  } catch (const std::system_error&) {}   // fewer of them, then
  work();
  for (auto& x : t) x.join();
  if (first) std::rethrow_exception(first);
}

}  // namespace ak
