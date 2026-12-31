// The app's side of AI: what the tools act on (Host), the questions put to the person,
// and the AI tab. Everything runs on the main thread.
#pragma once

#include <akriti/ai/chat.hpp>
#include <akriti/ai/connect.hpp>
#include <akriti/ai/desk.hpp>
#include <akriti/render/viewport.hpp>

#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace ak::app {

class App;

class AiScreen : public ai::Host {
 public:
  explicit AiScreen(App& app);
  ~AiScreen() override;

  void pump();   // every turn of the main loop, also while the window is minimised
  void draw();   // questions and windows, on top of either screen
  void tab();    // the AI tab of the side panel
  void openSetup();   // the window that connects AI apps (ai_connect.cpp)
  void fill(const std::string& words);   // puts words in the box of the AI tab, for the person to send or change

  // ai::Host
  Document& doc() override;
  BimScreen bimScreen() override;
  void bimRefresh() override;
  void bimTaken() override;
  graph::Graph& graph() override;
  std::string filePath() const override;
  bool unsaved() const override;
  std::uint64_t fileKey() const override;
  std::vector<OpenFile> files() const override;
  void withFile(std::uint64_t key, const std::function<void()>& f) override;
  ai::json screen() const override;
  Plane activePlane() const override;
  std::string viewCommand(const std::string& line) override;
  std::vector<std::uint8_t> picture(const ai::PictureRequest& q) override;
  void graphChanged() override;
  void zoomTo(const std::vector<ObjectId>& ids) override;
  void open(const std::string& path) override;
  bool ownsModel(const std::string& ending) const override { return ending == "ish" || ending == "akr" || ending == "3dm"; }
  void import(const std::string& path) override;
  void save(const std::string& path) override;
  onefile::Links* links() override;
  void prepare() override;
  draft::Session* drafting() override;
  draft::MemDb* drawing() override;
  std::string drawingPath() const override { return filePath(); }
  void openDrawing(const std::string& path) override { open(path); }
  void exportDrawing(const std::string& path) override;
  void drawingChanged() override;
  void takenBack(bool wasUnsaved) override;
  ai::json sketch(const std::string& op, const ai::json& args) override;
  void showScreen(const std::string& name) override { screenWanted_ = name; }

 private:
  std::string busy() const;
  void questions();
  void setupWindow();
  void outsideApps();
  void conversation();
  void showTouched(const std::string& touched);
  void serviceSettings();
  void useService(int i);
  void loadSettings();
  void saveSettings();
  void shareAnswers();
  void offer();
  void offerQuiet(const std::vector<std::string>& ids);
  void lookForApps();
  void connect(const std::string& id);
  void listen(bool on);

  std::array<std::uint64_t, 3> joined_{};  // the project and its two sides when they were last matched
  bool empty_ = false;                     // there was nothing before the script
  std::atomic<bool> closing_{false};  // before desk_ and chat_, whose threads read it
  App& app_;
  ai::Desk desk_;
  ai::Chat chat_;
  // Claude, a model on this computer, another service: each keeps its own settings.
  std::array<ai::Service, 3> services_;
  int which_ = 0;
  std::string words_, newKey_;
  // what is picked, in words, as last worked out
  std::string picked_;
  std::uint64_t pickedAt_ = 0, pickedHash_ = 0;
  bool wordsWanted_ = false;       // the box takes the keyboard when next drawn
  bool caretToEnd_ = false;
  bool hasKey_ = false;
  int openTab_ = -1;
  std::uint64_t seen_ = 0;       // chat changes already scrolled to
  std::unique_ptr<render::ViewportRenderer> eye_;  // draws pictures without touching the person's views
  bool on_ = true;
  bool setup_ = false;
  std::vector<ai::AiApp> apps_;             // the AI apps on this computer, as last looked at
  double appsAt_ = -1e9;
  std::map<std::string, std::string> told_; // under an app in the window: what to do next, or what went wrong
  std::string offerSays_;                   // after Connect in the offer
  bool offered_ = false;                    // the person has answered the offer once
  bool quietOffered_ = false;               // and the one to end the AI apps' own questions
  std::string screenWanted_;                // a script's screen(), once it has ended
  std::filesystem::file_time_type settingsAt_{};
  double sharedAt_ = 0;
  std::uint64_t asking_ = 0;     // the question on screen
  double askedAt_ = 0;
  bool remember_ = true;
  double lastUsed_ = 0;
  std::uint64_t loggedTotal_ = 0;  // activity already written to the command log
};

}  // namespace ak::app
