// The app's side of AI: what the tools act on (Host), the questions put to the person,
// and the AI tab. Everything runs on the main thread.
#pragma once

#include <akriti/ai/desk.hpp>
#include <akriti/render/viewport.hpp>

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

  // ai::Host
  Document& doc() override;
  graph::Graph& graph() override;
  std::string filePath() const override;
  bool unsaved() const override;
  ai::json screen() const override;
  Plane activePlane() const override;
  std::string viewCommand(const std::string& line) override;
  std::vector<std::uint8_t> picture(const ai::PictureRequest& q) override;
  void graphChanged() override;
  void zoomTo(const std::vector<ObjectId>& ids) override;
  void open(const std::string& path) override;
  void import(const std::string& path) override;
  void save(const std::string& path) override;

 private:
  std::string busy() const;
  void questions();
  void setupWindow();
  void outsideApps();
  void loadSettings();
  void saveSettings() const;
  void listen(bool on);

  App& app_;
  ai::Desk desk_;
  std::unique_ptr<render::ViewportRenderer> eye_;  // draws pictures without touching the person's views
  bool on_ = true;
  bool setup_ = false;
  std::uint64_t asking_ = 0;     // the question on screen
  double askedAt_ = 0;
  bool remember_ = true;
  double lastUsed_ = 0;
  std::uint64_t loggedTotal_ = 0;  // activity already written to the command log
};

}  // namespace ak::app
