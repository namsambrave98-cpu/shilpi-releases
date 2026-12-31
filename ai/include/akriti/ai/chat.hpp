// The conversation in Akriti's own AI panel: sends what the person writes to an AI
// service, runs the tools it asks for, and goes on until it has answered.
// Main thread only; requests run on a background thread.
#pragma once

#include <akriti/ai/desk.hpp>
#include <akriti/ai/http.hpp>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ak::ai {

struct Service {
  enum Kind { Claude, Compatible } kind = Claude;  // Compatible: OpenAI-style, such as Ollama and LM Studio
  std::string address = "https://api.anthropic.com/v1";
  std::string model = "claude-opus-5-6";
  std::string effort = "medium";  // Claude only
  bool pictures = true;           // the model can look at pictures
  std::string keyName() const;    // a key belongs to one address and is never sent to another
  bool operator==(const Service&) const = default;
};

class Chat {
 public:
  using Send = std::function<HttpReply(const HttpRequest&, const std::atomic<bool>& stop)>;
  explicit Chat(Desk& desk, Send send = httpSend);
  ~Chat();

  struct Line {
    enum Who { Person, Ai, Did, Problem } who = Ai;
    std::string text;
    std::string touched;     // Did: what was made or changed, as "#1-7 #9"
  };

  Service service;
  std::function<void()> wake;  // from the background thread
  std::function<bool()> hasSteel;  // is there structural steel to talk about

  void say(const std::string& text);
  void retry();                // after a problem: ask again without new words
  void stop();
  void clear();
  void pump();
  bool working() const { return state_ != Idle; }
  bool canRetry() const { return state_ == Idle && failed_; }
  const char* doing() const;
  const std::deque<Line>& lines() const { return lines_; }
  std::uint64_t changes() const { return changes_; }

  // Models the service offers, asked in the background.
  void askModels();
  const std::vector<std::string>& models() const { return models_; }
  const std::string& modelsProblem() const { return modelsProblem_; }
  bool askingModels() const { return askingModels_; }

  json body() const;  // the next request, for tests
  bool talkingSteel() const { return steel_; }

 private:
  enum State { Idle, Asking, Tools };
  struct Job {
    std::thread thread;
    std::atomic<bool> stop{false}, done{false};
    HttpReply reply;
  };
  void ask();
  void answered(const HttpReply& r);
  void answeredClaude(const json& j);
  void answeredCompatible(const json& j);
  void runTools(std::vector<json> calls);  // {id, name, input}
  void nextTool();
  void toolsDone();
  void problem(const std::string& text);
  void add(Line::Who w, const std::string& t);
  std::unique_ptr<Job> start(HttpRequest r);
  std::vector<std::pair<std::string, std::string>> headers(bool& missingKey) const;
  std::string errorText(const HttpReply& r) const;

  Desk& desk_;
  Send send_;
  State state_ = Idle;
  bool failed_ = false;
  bool steel_ = false;  // once the talk is about steel it stays so: the service wants the same words each turn
  json messages_ = json::array();  // only ever added to: the service checks that earlier turns are unchanged
  Service::Kind historyKind_ = Service::Claude;
  std::deque<Line> lines_;
  std::uint64_t changes_ = 0;
  std::unique_ptr<Job> job_, modelsJob_;
  std::vector<json> calls_;
  std::vector<json> results_;
  std::uint64_t toolId_ = 0;
  int rounds_ = 0;
  std::vector<std::string> models_;
  std::string modelsProblem_;
  bool askingModels_ = false;
};

}  // namespace ak::ai
