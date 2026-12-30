// The open windows, as an AI app's connector sees them: which are there, which files each holds, and
// where a call belongs. A connection stays with the file it began in, so that several AI sessions can
// each work on a file of their own, and a person turning to another tab does not move an AI's work.
//
// Knows nothing about geometry, so the -mcp program stays small.
#pragma once

#include <akriti/ai/slots.hpp>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace ak::ai {

// What a window is asked beside the tools: the files it holds, without a question to the person.
// Names only once the person has allowed the app; before that, how many.
inline constexpr const char* kFilesCall = "open_files";
// Where a result says which file it came from: {"key","name","open", and for get_model "files"}.
inline constexpr const char* kAt = "akriti/at";
// Among the arguments: the key of the file a call is for.
inline constexpr const char* kAtArg = "_at";

class Windows {
 public:
  struct Window {
    int slot = 0;
    std::shared_ptr<Line> line;
  };
  // Connects to the windows that are open, leaving out the slots given.
  using Look = std::function<std::vector<Window>(const std::set<int>& have)>;
  explicit Windows(Look look, double patience = 4) : look_(std::move(look)), patience_(patience) {}

  // `done` is called once, now or later. "file" in the arguments names an open file.
  void call(const json& tag, const std::string& tool, const json& args, const ClientInfo&, Channel::Done done);
  void cancel(const json& tag);
  // The name under which a window has this file open; empty when none has.
  std::string openHere(const std::string& path, const ClientInfo&);
  void close() { open_.clear(); }

 private:
  struct File {
    int slot = 0;
    std::uint64_t key = 0;
    std::string name, path, label;   // the label is its own among all that are open
    bool front = false;              // on the screen, in the window used last
  };
  struct Seen {
    std::vector<File> files;
    std::vector<int> closed;         // windows that have not allowed this app yet, or are too busy to say
    int front = -1;                  // the window used last
  };
  // Where this connection works. Answers set it, on threads of their own.
  struct Place {
    std::mutex m;
    int slot = -1;                   // -1: nowhere yet
    std::uint64_t key = 0;
    std::string name;
    bool lost = false;               // its file or window was closed
    std::set<std::pair<int, std::uint64_t>> used;
  };
  void forget(int slot);             // a window that was closed
  void refresh();                    // forgets windows that were closed, finds new ones
  Seen files(const ClientInfo&);
  static void label(Seen&);
  static json list(const Seen&);     // for the AI: the files that are open
  Look look_;
  double patience_;
  std::map<int, std::unique_ptr<Channel>> open_;   // by slot; touched by the calling thread only
  std::shared_ptr<Place> place_ = std::make_shared<Place>();
};

}  // namespace ak::ai
