#include <akriti/sculpt/trimesh.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace ak::sculpt {
namespace {

// Threads kept waiting, so that a brush dab does not pay for starting them.
class Pool {
 public:
  Pool() {
    const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    for (unsigned i = 1; i < n; ++i) threads_.emplace_back([this] { work(); });
  }
  ~Pool() {
    {
      std::lock_guard<std::mutex> l(m_);
      stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
  }
  void run(std::size_t n, std::size_t grain, const std::function<void(std::size_t, std::size_t)>& f) {
    std::unique_lock<std::mutex> one(one_, std::try_to_lock);
    if (!one || threads_.empty()) return f(0, n);  // a job inside a job runs where it is
    {
      std::lock_guard<std::mutex> l(m_);
      job_ = &f, n_ = n, step_ = std::max(grain, n / ((threads_.size() + 1) * 4) + 1), next_ = 0, busy_ = int(threads_.size()), ++round_;
    }
    wake_.notify_all();
    take();
    std::unique_lock<std::mutex> l(m_);
    done_.wait(l, [this] { return busy_ == 0; });
    job_ = nullptr;
  }

 private:
  void take() {
    for (;;) {
      const std::size_t a = next_.fetch_add(step_);
      if (a >= n_) return;
      (*job_)(a, std::min(a + step_, n_));
    }
  }
  void work() {
    std::uint64_t seen = 0;
    for (;;) {
      {
        std::unique_lock<std::mutex> l(m_);
        wake_.wait(l, [&] { return stop_ || round_ != seen; });
        if (stop_) return;
        seen = round_;
      }
      take();
      std::lock_guard<std::mutex> l(m_);
      if (--busy_ == 0) done_.notify_all();
    }
  }
  std::vector<std::thread> threads_;
  std::mutex m_, one_;
  std::condition_variable wake_, done_;
  const std::function<void(std::size_t, std::size_t)>* job_ = nullptr;
  std::size_t n_ = 0, step_ = 1;
  std::atomic<std::size_t> next_{0};
  int busy_ = 0;
  std::uint64_t round_ = 0;
  bool stop_ = false;
};

}  // namespace

void parallelFor(std::size_t n, std::size_t grain, const std::function<void(std::size_t, std::size_t)>& f) {
  if (n == 0) return;
  if (n <= grain) return f(0, n);
  static Pool pool;
  pool.run(n, grain, f);
}

}  // namespace ak::sculpt
