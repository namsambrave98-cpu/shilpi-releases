// Who may use Akriti's tools, and what the person has said yes or no to.
// Pure bookkeeping: the app draws the questions and saves the settings. Main thread only.
#pragma once

#include <akriti/ai/toolbox.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak::ai {

enum class Access { None, Look, Change };

// A question on the person's screen.
struct Question {
  enum Kind { Connect, File } kind = Connect;
  std::uint64_t id = 0;
  Caller caller;
  FileUse file;
  double asked = 0;
};

struct AllowedApp {
  std::string name;     // as shown when it was allowed
  std::string program;  // pipe::programKey of the program that started it
  Access access = Access::None;
};

class Gate {
 public:
  enum class Answer { Yes, No, Waiting };

  // Full access: an app nobody has answered for may look, change and use files without a question.
  // What the person did answer for an app ("only look", "not allowed") still counts.
  void setFull(bool on);
  bool full() const { return full_; }
  // `now` is any clock in seconds.
  Answer connect(const Caller& c, bool changes, double now);
  Answer file(const Caller& c, const FileUse& u, double now);
  // Allowed already, to look at least. Never asks.
  bool allowed(const Caller& c) const;
  // Full access, and no app was ever told no.
  bool everyone() const;
  // Uses up the yes for a file, so the next time asks again.
  void used(const Caller& c, const FileUse& u);

  const std::vector<Question>& questions() const { return questions_; }
  void answerConnect(std::uint64_t id, Access a, bool remember, double now);
  void answerFile(std::uint64_t id, bool yes, double now);

  // Remembered apps, for the settings file and the list in the app.
  const std::vector<AllowedApp>& remembered() const { return remembered_; }
  void forget(std::size_t i);
  void forgetSession();  // drops everything that was only allowed or refused for now
  std::string save() const;
  void load(const std::string& text);
  // The same after another window saved it: a yes given there counts here too, and so does one taken back.
  void reload(const std::string& text);
  std::function<void()> beforeAsking;   // called before a new connect question; may reload()

  // How the person sees a caller: the program Windows reports, and the name it gives itself if that says more.
  static std::string title(const Caller& c);

 private:
  static std::string keyOf(const Caller& c);
  std::optional<Access> said(const std::string& key) const;
  struct Said {
    bool yes = false;
    double until = 0;
  };
  std::vector<Question> questions_;
  std::vector<AllowedApp> remembered_;
  std::map<std::string, Access> session_;
  std::map<std::string, Said> files_;
  std::uint64_t next_ = 1;
  bool full_ = false;
};

}  // namespace ak::ai
