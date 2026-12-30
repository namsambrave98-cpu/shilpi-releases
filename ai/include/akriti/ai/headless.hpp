// Akriti without a window: one file with its model, its drawing and its nodes, for the
// command line, batch work and tests.
#pragma once

#include <akriti/ai/toolbox.hpp>

#include <functional>
#include <map>
#include <memory>

namespace ak::ai {

class Headless : public Host {
 public:
  Headless();
  ~Headless() override;

  // .akr, .dwg, .dxf and .akd replace what is there; other formats are added to it.
  void load(const std::string& path);
  // The file with everything in it (.akr), or the drawing or the model as another format.
  void write(const std::string& path);

  // Draws the 3D views; without it only the 2D drawing and pages have pictures.
  std::function<std::vector<std::uint8_t>(const Document&, const PictureRequest&)> eye;
  // Hears print() and remarks as they happen.
  std::function<void(const std::string&)> print;
  double seconds = 0;     // the longest one script may take; 0 = as long as it needs
  std::vector<std::string> args;   // `args` in a script

  Document& doc() override { return doc_; }
  graph::Graph& graph() override { return graph_; }
  std::string filePath() const override { return path_; }
  bool unsaved() const override { return doc_.contentCounter() != saved_.first || db_.change() != saved_.second; }
  std::string viewCommand(const std::string&) override { return {}; }   // zooming changes nothing without a window
  std::vector<std::uint8_t> picture(const PictureRequest& q) override;
  void open(const std::string& path) override;
  void import(const std::string& path) override;
  void save(const std::string& path) override { write(path); }
  onefile::Links* links() override { return &links_; }
  void prepare() override;
  draft::Session* drafting() override { return session_.get(); }
  draft::MemDb* drawing() override { return &db_; }
  std::string drawingPath() const override { return path_; }
  void openDrawing(const std::string& path) override;
  void exportDrawing(const std::string& path) override;
  void takenBack(bool wasUnsaved) override {
    if (!wasUnsaved) saved_ = {doc_.contentCounter(), db_.change()};
  }
  bool trusted() const override { return true; }
  double secondsAllowed() const override { return seconds; }
  std::vector<std::string> words() const override { return args; }
  void said(const std::string& s) override { if (print) print(s); }

 private:
  void remark(const std::string& s) { if (print && !s.empty()) print(s); }
  void fresh();
  Document doc_;
  graph::Graph graph_;
  draft::MemDb db_;
  std::unique_ptr<draft::Session> session_;
  onefile::Links links_;
  static std::string onDisk(const std::string& path);   // its size and time; empty when it is not there
  std::string disk_;                               // that of the open file, when it was read or saved here
  std::string path_, original_;                    // the DWG or DXF it came from, as a private copy
  std::map<std::string, std::string> extras_;      // other things kept in the .akr, passed on as they are
  std::pair<std::uint64_t, std::uint64_t> seen_{0, 0}, saved_{0, 0};
};

}  // namespace ak::ai
