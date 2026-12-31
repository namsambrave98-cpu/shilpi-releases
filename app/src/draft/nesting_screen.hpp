// The Nesting screen: parts, sheets, the run and what comes out of it, over the drafting screen.
// The work itself is in akriti/draft/nest_job; this is only what you see and touch.
#pragma once

#include <akriti/draft/nest_job.hpp>

#include <imgui.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace ak::app {

class NestingScreen {
 public:
  struct Host {
    std::function<draft::MemDb&()> drawing;                   // the drawing that is open
    std::function<std::vector<draft::Id>()> selected;         // what is selected in it
    std::function<bool(const std::string&, draft::MemDb&, std::string&)> read;          // a DWG, DXF or AKD file
    std::function<void(const std::string&, const std::function<void(draft::MemDb&)>&)> change;   // one undo step
    std::function<void(const std::string&)> print;            // the command line
    std::function<void(const std::string&)> show;             // open a written file with its program
    std::function<std::string()> drawingName;
  };
  ~NestingScreen();
  void setHost(Host h) { host_ = std::move(h); }
  bool open() const { return open_; }
  bool running() const { return run_ != nullptr; }
  // Shows the screen. Objects selected in the drawing are offered to the importer.
  void show();
  void frame(ImVec2 pos, ImVec2 size, float scale);

 private:
  struct Run {
    std::thread thread;
    std::atomic<bool> stop{false}, done{false};
    std::atomic<double> progress{0};
    std::mutex lock;
    std::vector<draft::nesting::Layout> fresh;
    std::string failed;
    double began = 0;
  };
  struct Importer {
    bool open = false, sheets = false, group = true;
    bool raise = true;                                        // bring it to the front, once
    std::vector<std::string> files;                           // empty: from the drawing
    std::vector<std::unique_ptr<draft::MemDb>> docs;
    std::vector<std::string> notes;
    std::vector<draft::nesting::LayerInfo> layers;
    draft::nesting::Job preview;
    std::vector<char> use;                                    // for each part found
    int loose = 0, doubled = 0, shown = 0;
    bool stale = true, fromDrawing = false;
    std::vector<draft::Id> ids;                               // from the drawing
    bool onlySelected = false;
  };

  Host host_;
  bool open_ = false;
  int tab_ = 1;                                               // 0 File, 1 Parts, 2 Sheets, 3 Nesting, 4 Export
  float k_ = 1;
  draft::nesting::Job job_;
  std::string path_, message_;
  bool unsaved_ = false, detailed_ = false;
  std::set<int> parts_, sheets_;                              // selected rows
  int anchor_ = 0;

  std::unique_ptr<Run> run_;
  std::vector<draft::nesting::Layout> results_;               // best first
  std::vector<std::pair<double, double>> graph_;              // seconds, utilisation
  draft::nesting::Job ran_;                                   // the job the results belong to
  double ranSeconds_ = 0;
  int result_ = 0, nest_ = 0;
  bool autoBest_ = true, uniqueOnly_ = true;
  float zoom_ = 1;
  ImVec2 pan_{0, 0};

  Importer imp_;
  // dialog values
  int number_ = 1;
  double value_ = 0, length_ = 2440, width_ = 1220, shapeX_ = 200, shapeY_ = 100;
  int shapeCount_ = 1;
  // Bent parts cut in two, and what they were before.
  struct Joined {
    draft::nesting::Part whole;
    std::string a, b;
  };
  draft::nesting::SplitOptions split_;
  bool splitSelected_ = false;
  std::string splitNote_;
  std::vector<Joined> joined_;
  bool splitBent();
  void joinAgain();
  int quantity_ = 100, editSheet_ = -1;
  char name_[96] = "";
  std::string ask_;                                           // which dialog to open next
  // export options
  draft::nesting::DrawOptions out_;
  bool multipleFiles_ = false, asDwg_ = false;

  void changed();                                             // the job is different now
  std::string freeName(const std::string& base) const;
  void start();
  void stop();
  void collect();
  const draft::nesting::Layout* layout() const;
  const draft::nesting::Job& shownJob() const { return results_.empty() ? job_ : ran_; }

  bool button(const char* label, bool enabled = true, const char* tip = nullptr);
  void group(const char* title);
  void endGroup();
  void ribbon(float height);
  void partsPage(ImVec2 size);
  void sheetsPage(ImVec2 size);
  void nestingPage(ImVec2 size);
  void exportPage(ImVec2 size);
  void filePage(ImVec2 size);
  void settingsColumn(ImVec2 size);
  void layoutView(ImVec2 size);
  void dialogs();
  void importer(ImVec2 pos, ImVec2 size);
  void importFiles(bool sheets);
  void importDrawing();
  void addFiles(const std::vector<std::string>& files);
  void refreshImport();
  void submitImport();
  void importCsv();
  void preview(const draft::nesting::Part& p, ImVec2 at, ImVec2 size, ImDrawList* dl);
  bool saveJob(bool as);
  void openJob();
  void newJob();
  void exportDxf();
  void exportParts();
  void exportText(const std::string& title, const std::string& name, const std::string& ext, const std::string& text, bool openAfter);
  void putIntoDrawing();
};

}  // namespace ak::app
