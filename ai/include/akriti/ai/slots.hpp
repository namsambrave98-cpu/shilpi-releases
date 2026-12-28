// Headless slots for AI apps: each is a file open in a program of its own (design-studio-cli serve),
// with no window, beside whatever the person has on the screen. Several work at once, and one
// that crashes takes nothing else with it.
//
// Knows nothing about geometry, so the -mcp program stays small.
#pragma once

#include <akriti/ai/mcp.hpp>
#include <akriti/ai/tool_list.hpp>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ak::ai {

// One end of a connection that carries lines: to the open window, or to a slot's program.
struct Line {
  virtual ~Line() = default;
  virtual bool send(const std::string& line) = 0;
  virtual bool receive(std::string& line) = 0;   // waits; false when closed
  virtual void stop() = 0;                       // from another thread: makes receive() return
};

// Tool calls to the program at the other end of a line. Answers come back in any order, on a
// thread of their own.
class Channel {
 public:
  using Done = std::function<void(json result)>;   // {"content":[...],"isError":bool}
  // `lost` is what a call is told when the other end goes away before answering it.
  Channel(std::shared_ptr<Line> line, std::string lost);
  ~Channel();
  bool open() const { return open_; }
  // False when it could not be sent; `done` is then not called. `tag` names the call for cancel().
  bool call(const json& tag, const std::string& tool, const json& args, const ClientInfo&, Done done);
  void cancel(const json& tag);
  void stop();   // ends the connection; calls still waiting are told `lost`

 private:
  void read();
  struct Waiting {
    json tag;
    Done done;
  };
  std::shared_ptr<Line> line_;
  std::string lost_;
  std::atomic<bool> open_{true};
  std::mutex m_, sending_;
  std::map<std::uint64_t, Waiting> waiting_;
  std::uint64_t next_ = 1;
  std::thread reader_;
};

// open_slot, list_slots and close_slot.
const std::vector<ToolInfo>& slotTools();
extern const char* const kSlotInstructions;

class Slots {
 public:
  // Starts the program of one slot. Null when it could not; `why` says why.
  using Start = std::function<std::unique_ptr<Line>(std::string& why)>;
  Slots(Start start, int most) : start_(std::move(start)), most_(most) {}

  // True when the call was for a slot (a slot tool, or a tool with "slot"); `done` is then called
  // once, now or later. False: it is for the open window.
  bool call(const json& tag, const std::string& tool, const json& args, const ClientInfo&, Channel::Done done);
  void cancel(const json& tag);

 private:
  struct Slot {
    std::unique_ptr<Channel> channel;
    std::shared_ptr<Line> line;
    std::string file;
    // Answers arrive on the channel's own thread, which must never be the one to take a slot
    // apart: they only set this and stop the line.
    std::shared_ptr<std::atomic<bool>> closed = std::make_shared<std::atomic<bool>>(false);
  };
  void reap();   // forgets slots that were closed or whose program is gone
  Slot* find(const json& number);
  Start start_;
  int most_;
  int next_ = 1;
  std::map<int, std::shared_ptr<Slot>> slots_;   // touched by the calling thread only
};

// A script line that saves to `path`: save() for the formats it writes, exportTo() for the rest.
std::string saveScript(const std::string& path);

// How to add the -mcp program to an AI app, as text to show the person. Empty for an unknown app.
// `app`: claude-code, claude-desktop, codex, gemini, vscode, cursor, lmstudio.
std::string setupText(const std::string& app, const std::string& program, const std::vector<std::string>& args);

}  // namespace ak::ai
