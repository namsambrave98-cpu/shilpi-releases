#include "beside.hpp"

#include <akriti/trace.hpp>

#include <Standard_Failure.hxx>

#include <exception>
#include <stdexcept>
#include <thread>
#include <utility>
#if defined(__APPLE__)
#include <pthread.h>
#endif

namespace ak::app {

Beside::~Beside() {
  stop();
  const std::lock_guard g(s_->lock);
  s_->over = true;
  s_->wake.notify_all();
}

void Beside::add(const std::string& what, std::function<std::string()> fn) {
  auto p = std::make_shared<Piece>();
  p->what = what, p->fn = std::move(fn), p->began = std::chrono::steady_clock::now();
  const std::lock_guard g(s_->lock);
  if (!s_->started) {
#if defined(__APPLE__)
    // Threads other than the first get half a megabyte there, too little for the geometry kernel.
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 * 1024 * 1024);
    pthread_t t;
    auto* own = new std::shared_ptr<Shared>(s_);
    const int failed = pthread_create(&t, &attr, [](void* a) -> void* {
      std::unique_ptr<std::shared_ptr<Shared>> s(static_cast<std::shared_ptr<Shared>*>(a));
      loop(*s);
      return nullptr;
    }, own);
    pthread_attr_destroy(&attr);
    if (failed) {
      delete own;
      throw std::runtime_error("there was no room to work beside the window");
    }
    pthread_detach(t);
#else
    std::thread(loop, s_).detach();
#endif
    s_->started = true;
  }
  s_->waiting.push_back(std::move(p));
  s_->wake.notify_all();
}

void Beside::loop(std::shared_ptr<Shared> s) {
  std::unique_lock g(s->lock);
  while (true) {
    s->wake.wait(g, [&] { return s->over || !s->waiting.empty(); });
    if (s->waiting.empty()) return;
    const auto p = s->under = s->waiting.front();
    s->waiting.pop_front();
    p->began = std::chrono::steady_clock::now();
    g.unlock();
    trace::note("beside the window: " + p->what);
    std::string said;
    try {
      if (!work::aside(p->job, [&] { said = p->fn(); })) said = p->what + " was stopped";
    } catch (const Standard_Failure& e) {
      said = p->what + " failed: " + (e.GetMessageString() && *e.GetMessageString() ? e.GetMessageString() : "the geometry kernel reported an error");
    } catch (const std::exception& e) {
      said = p->what + " failed: " + e.what();
    } catch (...) {
      said = p->what + " failed";
    }
    p->fn = nullptr;  // the copy of the model goes here, not on the window's thread
    trace::note("ended: " + p->what);
    g.lock();
    s->under = nullptr;
    s->said.push_back(std::move(said));
    s->wake.notify_all();
  }
}

std::optional<Beside::Now> Beside::now() const {
  const std::lock_guard g(s_->lock);
  const auto p = s_->under ? s_->under : s_->waiting.empty() ? nullptr : s_->waiting.front();
  if (!p) return std::nullopt;
  const int more = int(s_->waiting.size()) - (s_->under ? 0 : 1);
  return Now{p->what, int(std::chrono::duration<double>(std::chrono::steady_clock::now() - p->began).count()), more, p->job.cancelled()};
}

void Beside::stop() {
  const std::lock_guard g(s_->lock);
  for (auto& p : s_->waiting) s_->said.push_back(p->what + " was stopped");
  s_->waiting.clear();
  if (s_->under) s_->under->job.cancel();
}

std::vector<std::string> Beside::said() {
  const std::lock_guard g(s_->lock);
  return std::exchange(s_->said, {});
}

bool Beside::wait(std::chrono::milliseconds most) {
  std::unique_lock g(s_->lock);
  return s_->wake.wait_for(g, most, [&] { return !s_->under && s_->waiting.empty(); });
}

}  // namespace ak::app
