// Wrap: from a mesh to a polysurface, in one press or stage by stage. It stands on the left side while the Wrap tab is
// picked (wrap_side.cpp), or in a window of its own where that side is hidden. Every value starts
// on "Auto", worked out from the tolerance and the form of the mesh, and can be typed over. The
// long stages run beside the app, which stays usable.
#pragma once

#include <akriti/document.hpp>
#include <akriti/reverse.hpp>

#include <imgui.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace ak::app {

class ReversePanel {
 public:
  using Print = std::function<void(const std::string&)>;
  using Run = std::function<void(const std::string&)>;  // a command line, as if typed
  using Dock = std::function<bool()>;                    // brings the Wrap tab up; false when its side cannot show
  ReversePanel(Document& doc, Print print, Run run, Dock dock);
  ~ReversePanel();

  // Every frame: takes in results, and draws the window when it is open.
  void frame(float scale);
  // On the left side: `set` is the place of its toolbar among all, so that it comes in as they do.
  void side(ImVec2 pos, ImVec2 size, float scale, int set);
  // "ReverseEngineer" brings it up. While it shows, a bare "ConstructPatches" and its like run here, beside the app and
  // with the settings that show. True when the line was one of these.
  bool command(const std::string& line, bool typed);
  void documentReplaced();
  bool moving() const { return job_ && (open_ || ImGui::GetFrameCount() - docked_ < 3); }   // its bar shows and moves

 private:
  // What a stage does beside the app; what it returns is then done in the app.
  using Apply = std::function<void()>;
  using Work = std::function<Apply(const reverse::Progress&)>;
  struct Job {
    std::thread thread;
    std::atomic<bool> done{false}, cancel{false};
    std::mutex lock;
    std::string progress, error;
    Apply apply;
    std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
  };

  void window(float scale);
  void running(float scale);              // what a stage is doing, and the ways to end it
  void colours(const MeshPtr& m);         // how far off the surfaces are, as colours on the mesh
  void outcome(float scale);              // what came of it, with what to do next
  void body(float scale);
  bool beginStage(int which, const char* name, const char* icon, const std::string& state, bool done, float scale);
  void endStage(int which, float scale);
  void runAuto();
  void runDoctor(bool mend);
  void runContours();
  void runPatches();
  void runGrids();
  void runFit();
  void forget();
  int saidBy() const;                     // the stage `say_` is about, -1 = the whole
  void said(int which);
  bool take(ObjectId id);                 // works on that mesh from now on
  void followSelection();
  void start(const std::string& stage, Work work);
  void take();
  void stop();
  void useSelection();
  void refresh();                         // the mesh's figures and the estimate for the tolerance
  double room() const;                    // memory that a stage may take
  MeshPtr mesh() const;
  MeshPtr network() const;
  ObjectId addMesh(Mesh m, const std::string& name, const std::string& layer, Color color);
  void addSurfaces(ObjectId from, const reverse::Result& r, const std::string& tag, const FaceNames& names, double tolerance);
  void hide(ObjectId id);
  void hideColours();
  void show(ObjectId id);

  Document& doc_;
  Print print_;
  Run run_;
  Dock dock_;
  int docked_ = -10;                      // the frame it last stood on the left side
  int stageOpen_ = -1;
  float stageHigh_[5] = {};               // of each stage's settings
  bool open_ = false;
  std::unique_ptr<Job> job_;
  std::string stage_, say_;
  std::shared_ptr<std::atomic<bool>> enough_;  // set: the best result so far will do

  ObjectId mesh_ = 0, net_ = 0, gridId_ = 0, surfaces_ = 0;
  std::string checked_, contours_, grids_, surfaced_;   // what has come of the stages, beside their names
  std::string headline_, within_, limit_, farthest_, noted_, detail_;   // the last surfaces in short and in full
  int results_ = 0;
  std::string next_;                                   // a stage asked for before the mesh was read
  ObjectId followed_ = 0;
  std::uint64_t looked_ = ~std::uint64_t(0);
  reverse::Estimate estimate_;
  bool estimated_ = false;

  // 0 or "auto" everywhere means: take it from the estimate.
  double tolerance_ = 0;
  double foldAngle_ = 35, sensitivity_ = 0.5, tension_ = 0.3;
  bool autoTolerance_ = true, autoPatches_ = true, autoGrid_ = true, autoControl_ = true;
  int patches_ = 0, mostPatches_ = 0, grid_ = 0, control_ = 7, mostControl_ = 0;
  double outliers_ = 0.5;
  int method_ = 0, continuity_ = 0;
  bool join_ = true;
  double grow_ = 2.5;     // joined surfaces may take this many times the control points
  double follow_ = 0.4;   // patch sizes: 0 all alike, 1 small where it bends
  double free_ = 0;       // memory left on this computer when last looked
};

}  // namespace ak::app
