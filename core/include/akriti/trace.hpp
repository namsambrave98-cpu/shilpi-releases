// A small log of starting up, and of every time the screen stands still later. It
// says where things stop on a computer nobody can look into.
#pragma once

#include <filesystem>
#include <string>

namespace ak::trace {
void open(const std::filesystem::path& path);  // starts the log afresh, and a thread that reports waits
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
}  // namespace ak::trace
