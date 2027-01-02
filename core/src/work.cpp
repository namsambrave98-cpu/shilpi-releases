#include <akriti/work.hpp>

#include <Message_ProgressScope.hxx>

#include <exception>

namespace ak::work {
namespace {

thread_local Job* gJob = nullptr;
Runner gRunner;
Behind gBehind;
std::atomic<bool> gByHand{false};
std::atomic<unsigned> gStops{0};

// Looked at by OpenCASCADE, also from the threads of its own pool, so it only reads the flag.
class Indicator : public Message_ProgressIndicator {
 public:
  explicit Indicator(const Job* job) : job_(job) {}
  Standard_Boolean UserBreak() override { return job_->cancelled(); }

 protected:
  void Show(const Message_ProgressScope&, const Standard_Boolean) override {}

 private:
  const Job* job_;
};

struct Scope {
  explicit Scope(Job* job) { gJob = job; }
  ~Scope() { gJob = nullptr; }
};

}  // namespace

Job* current() { return gJob; }
bool cancelled() { return gJob && gJob->cancelled(); }
void check() {
  if (cancelled()) throw Cancelled{};
}

Progress::Progress() {
  if (gJob) indicator_ = new Indicator(gJob);
}
Message_ProgressRange Progress::range() { return indicator_.IsNull() ? Message_ProgressRange() : indicator_->Start(); }

void setRunner(Runner runner) { gRunner = std::move(runner); }
bool interactive() { return static_cast<bool>(gRunner); }
unsigned stops() { return gStops; }

void setBehind(Behind taker) { gBehind = std::move(taker); }
bool behind(const std::string& what, std::function<std::string()> fn) { return canGoBehind() && gBehind(what, std::move(fn)); }
bool canGoBehind() { return gBehind && gByHand; }
ByHand::ByHand(bool on) : before_(gByHand.exchange(on)) {}
ByHand::~ByHand() { gByHand = before_; }

void run(const std::string& what, const std::function<void()>& fn, Stop stop) {
  if (gJob || !gRunner) {
    fn();
    check();
    return;
  }
  Job job;
  std::exception_ptr failed;
  gRunner(what, job, stop, [&] {
    Scope scope(&job);
    try {
      fn();
    } catch (...) {
      failed = std::current_exception();
    }
  });
  // A stop wins over whatever came of it: the person asked for the model as it was.
  if (stop == Stop::Allowed && job.cancelled()) {
    ++gStops;
    throw Cancelled{};
  }
  if (failed) std::rethrow_exception(failed);
}

bool aside(Job& job, const std::function<void()>& fn) {
  Scope scope(&job);
  try {
    fn();
  } catch (const Cancelled&) {
    return false;
  }
  return !job.cancelled();
}

}  // namespace ak::work
