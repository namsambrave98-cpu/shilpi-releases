// Another program started by this one, talked to in lines over its standard input and output.
// The AI connection starts a design-studio-cli for each headless slot, and a batch run one for each file.
//
// Nothing here knows about AI or geometry.
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace ak::proc {

class Child {
 public:
  struct Impl;
  // `mergeErrors`: what it writes to standard error arrives with its output; otherwise it goes
  // where this program's own errors go. Null when it could not be started; `why` says why.
  static std::unique_ptr<Child> start(const std::string& program, const std::vector<std::string>& args, std::string& why,
                                      bool mergeErrors = false);
  ~Child();  // closes its input, then ends it if it is still there
  Child(const Child&) = delete;
  Child& operator=(const Child&) = delete;

  bool send(const std::string& line);       // false when it is gone
  bool receive(std::string& line);          // waits; false when it has nothing more to say
  void closeInput();
  int wait();                               // its exit code; -1 when it did not end by itself
  void kill();                              // may be called while another thread waits in receive()

 private:
  explicit Child(std::unique_ptr<Impl> i);
  std::unique_ptr<Impl> impl_;
};

// The full path of the program that is running.
std::string ownProgram();
// Starts a program and lets it live on by itself, as a person would open it.
bool launch(const std::string& program, std::string& why);

}  // namespace ak::proc
