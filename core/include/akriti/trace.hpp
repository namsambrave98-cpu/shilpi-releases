// A small log of starting up, and of every time the screen stands still later. It
// says where things stop on a computer nobody can look into.
#pragma once

#include <filesystem>
#include <string>

namespace ak::trace {
// Starts the log afresh, and a thread that reports waits. The log of a run that did not close properly is kept
// beside it as crash-log-<date>-<time>.txt.
void open(const std::filesystem::path& path);
void keepUnfinished(const std::filesystem::path& log);   // the part of `open` that keeps it, for one closed log
void note(const std::string& what);      // one line with the time
void beat(const std::string& doing);     // once for every picture: a gap is written down, with what was going on
// Something that may take long: written when it starts, and how long it took when it ends.
class Step {
 public:
  explicit Step(std::string what);
  ~Step();
  Step(const Step&) = delete;
  Step& operator=(const Step&) = delete;

 private:
  std::string what_;
  double from_ = 0;
  int id_ = -1;
};
// Where the time of a picture goes: with AKRITI_TIMES set, the average and the longest time of
// each named part are printed every two seconds. Without it a timer costs next to nothing.
class Timer {
 public:
  explicit Timer(const char* part) : part_(on() ? part : nullptr) {
    if (part_) from_ = now();
  }
  ~Timer() {
    if (part_) took(part_, now() - from_);
  }
  Timer(const Timer&) = delete;
  Timer& operator=(const Timer&) = delete;
  static bool on();
  static double now();                            // milliseconds
  static void took(const char* part, double ms);  // adds to a part
  static void picture();                          // one picture is finished

 private:
  const char* part_;
  double from_ = 0;
};
}  // namespace ak::trace
