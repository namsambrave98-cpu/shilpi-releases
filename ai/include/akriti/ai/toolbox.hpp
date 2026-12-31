// Runs the tools of tool_list.hpp on a document. The desktop app, the tests and any
// other front end supply a Host; everything the tools may do goes through it.
#pragma once

#include <akriti/ai/revit.hpp>
#include <akriti/ai/bim.hpp>
#include <akriti/ai/tool_list.hpp>
#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/graph.hpp>
#include <akriti/onefile.hpp>

#include <cstdint>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace ak::ai {

// Something the AI should hear about and can put right.
struct ToolError : std::runtime_error {
  using std::runtime_error::runtime_error;
};
struct FileUse;
// A script wants files the person has not said yes to. It has done nothing: ask, then call again with the yes.
struct NeedFiles {
  std::vector<FileUse> uses;
};

// Who is asking. Shown to the person and written in the undo list.
struct Caller {
  std::string name = "AI";   // as the app calls itself
  std::string program;       // full path of the program that started the connection, from the operating system
  bool panel = false;        // Akriti's own AI panel
  std::uint64_t session = 0; // one connection: two chats of one AI app can work at the same time
};

struct PictureRequest {
  std::string view = "perspective", style = "shaded";
  std::vector<ObjectId> ids;
  std::vector<draft::Id> drawn;   // the same in the 2D drawing
  std::vector<double> window;     // x, y, x, y: only this part of the 2D drawing
  double turn = 0;
  int width = 800, height = 560;
  bool marks = false;             // write part marks beside pieces
  std::vector<std::pair<Vec3, std::string>> labels;   // what to write, and where in the model
};

class Host {
 public:
  virtual ~Host() = default;
  virtual Document& doc() = 0;
  virtual graph::Graph& graph() = 0;
  virtual std::string filePath() const { return {}; }
  virtual bool unsaved() const { return false; }
  // The files that are open. doc() and all the rest is about one of them, fileKey().
  struct OpenFile {
    std::uint64_t key = 0;
    std::string name, path;   // no path before it is saved
    bool front = false;       // the one the person sees
  };
  virtual std::uint64_t fileKey() const { return 0; }
  virtual std::vector<OpenFile> files() const { return {}; }
  // Runs `f` with that file as the one worked on, and gives the person theirs back.
  virtual void withFile(std::uint64_t key, const std::function<void()>& f) { (void)key, f(); }
  // Facts about the screen for get_model: views, the persona, other open windows.
  virtual json screen() const { return json::object(); }
  virtual Plane activePlane() const { return Plane::worldXY(); }
  // A command that acts on the views. Returns what it printed; throws when it can't.
  virtual std::string viewCommand(const std::string& line) { throw ToolError("\"" + line + "\" needs the app's window"); }
  virtual std::vector<std::uint8_t> picture(const PictureRequest&) { throw ToolError("Pictures need the app's window"); }
  virtual void graphChanged() {}  // edit_graph has run
  virtual void zoomTo(const std::vector<ObjectId>&) {}
  // The model is another one now (open_model replaced it).
  virtual void open(const std::string& path);    // .akr: replaces the model
  // Files with this ending are whole files here, opened by themselves; others are added to the model.
  virtual bool ownsModel(const std::string& ending) const { return ending == "ish" || ending == "akr"; }
  virtual void import(const std::string& path);  // anything else: adds to it
  virtual void save(const std::string& path);
  virtual void exportTo(const std::string& path, bool selectedOnly);

  // ---- the 2D drawing that is one file with the model; null when there is none
  virtual onefile::Links* links() { return nullptr; }
  // Before anything is looked at or changed: what was done on one side shows on the other.
  virtual void prepare() {}
  virtual draft::Session* drafting() { return nullptr; }
  virtual draft::MemDb* drawing() { return nullptr; }
  virtual std::string drawingPath() const { return {}; }
  virtual void openDrawing(const std::string&) { throw ToolError("2D drawings need the drafting side"); }
  // A copy of the drawing as .dwg, .dxf, .akd or .pdf; the open file stays the one it is.
  virtual void exportDrawing(const std::string&) { throw ToolError("2D drawings need the drafting side"); }
  virtual void drawingChanged() {}   // a script changed the drawing or the model

  // ---- the Sketch screen: a page of its own beside the open files (app/sketch/js/ai.js has the calls).
  // Everything from its first change on is kept with "commit" or taken back with "rollback".
  virtual json sketch(const std::string& op, const json& args) {
    (void)op, (void)args;
    throw ToolError("Sketches are drawn in the " AK_APP_NAME " window; this work has none");
  }
  // Brings one of the screens up when the script has ended: 2d, 3d, bim or sketch.
  virtual void showScreen(const std::string& name) { throw ToolError("The " + name + " screen needs the app's window"); }

  // A script was taken back, so everything is as it was; the counters that tell of changes are not.
  virtual void takenBack(bool wasUnsaved) { (void)wasUnsaved; }

  // ---- the BIM screen, when it is up and holds this file's model; nothing = Lapin runs without a window
  struct BimScreen {
    link::BimSync* sync = nullptr;
    int port = 0;
  };
  virtual BimScreen bimScreen() { return {}; }
  virtual void bimRefresh() {}  // before a script: what was done on the BIM screen comes into the file
  virtual void bimTaken() {}    // the file now holds what the BIM screen holds

  // The command line: a person who runs a script there has said yes to its files, and it may read and write text.
  virtual bool trusted() const { return false; }
  virtual double secondsAllowed() const { return 20; }
  virtual void said(const std::string&) {}           // print(), as it happens
  virtual std::vector<std::string> words() const { return {}; }  // `args` in a script
};

// What a call will do to a file, for the question put to the person.
struct FileUse {
  bool write = false;
  std::string path;     // full path
  bool exists = false;  // writing replaces a file
  std::string line;     // the command line, when a command does it
  bool replacesModel = false;
  bool folder = false;  // the path is a folder that files are written into
  std::vector<std::string> also;  // more new files of the same call, asked about together
  std::string key() const;  // the same for the same act
};

struct ToolResult {
  json data = json::object();
  std::vector<std::uint8_t> png;
  json toMcp() const;  // {"content":[...],"isError":false}
};

// Remembers the graph on both sides of each AI edit, so the person's Undo and Redo
// bring the graph back together with the objects it made.
class GraphUndo {
 public:
  void note(const std::string& label, const std::string& noteBefore, const std::string& before, const std::string& after);
  // Call when the document may have changed. True when it swapped the graph.
  bool sync(Document& doc, graph::Graph& g);

 private:
  struct Step {
    std::string label, noteBefore, before, after;
  };
  std::vector<Step> steps_;
  std::string seen_;
  std::uint64_t counter_ = 0;
  const void* doc_ = nullptr;
};

class ToolBox {
 public:
  explicit ToolBox(Host& h) : host_(h) {
    link::registerLapinCommands();
    registerRevitCommands();
  }
  // Do it. `approved` holds the keys of the file uses the person said yes to; throws NeedFiles when a script
  // wants others. `mayChange` false: a script that changes anything is taken back and refused.
  ToolResult call(const std::string& tool, const json& args, const Caller& caller, const std::vector<std::string>& approved = {},
                  bool mayChange = true);
  // One line for the app's activity list, such as "ran a script: drill holes".
  static std::string describe(const std::string& tool, const json& args);
  // Call every frame.
  void sync() { graphUndo_[host_.fileKey()].sync(host_.doc(), host_.graph()); }

 private:
  friend class Script;
  json getModel() const;
  json runScript(const json& a, const Caller& c, const std::vector<std::string>& approved, bool mayChange);
  json undoChange(const Caller& c);
  std::string findNodes(const std::string& words) const;
  json getGraph() const;
  json editGraph(const json& operations);
  std::vector<std::uint8_t> picture(const json& a);
  std::string label(const json& a, const Caller& c, const std::string& fallback) const;

  // Lapin holding the worked-on file's BIM model. Throws ToolError when there is none to be had.
  Host::BimScreen bim();

  Host& host_;
  std::unique_ptr<BimEngine> engine_;                 // without a window, started when first needed
  std::shared_ptr<const std::string> engineHas_;      // the model it holds
  std::uint64_t engineFile_ = 0;
  bool engineLoaded_ = false;
  std::uint64_t sketchSteps_ = 0;
  double waited_ = 0;                                 // seconds the engine took to start, which no script is charged for
  std::map<std::uint64_t, GraphUndo> graphUndo_;   // of each open file
  // What each script changed, so that taking it back undoes both sides or only the one.
  struct Step { std::string label; bool three = false, two = false; onefile::Links links; std::uint64_t file = 0, session = 0;
                bool bim = false; std::shared_ptr<const std::string> bimBefore{}, bimAfter{};
                std::string sketch{};      // what the Sketch page calls this step; empty: nothing changed there
                // With the BIM screen up: its newest step when the script had ended, and how many the script made there.
                std::string bimTop{}; int bimCount = 0;
                bool onlyBim = false; };           // nothing else was made or changed, only what shows the BIM model
  std::vector<Step> steps_;
};

// A 2D drawing or a page to print, as a PNG picture, without a graphics card.
std::vector<std::uint8_t> flatPicture(Host& h, const PictureRequest& q);
// Writes labels onto a picture of w x h pixels (RGBA, top row first), at places given in pixels.
void writeLabels(std::vector<std::uint8_t>& rgba, int w, int h, const std::vector<std::pair<std::array<double, 2>, std::string>>& labels);
// "end plate 144 between b/1001 and c/1001, needs checking"; empty when nothing of it is steel.
std::string steelWords(const Document& doc, const std::vector<ObjectId>& ids);
// A drawn view of the steel: "drawing:MARK", "joint:#57", "assembly:B/1", "elevation:A" or "plan:4000".
std::vector<std::uint8_t> steelPicture(Document& doc, const std::string& view, int width);
// The same of a drawing that belongs to no open file, such as a plan the BIM engine drew.
std::vector<std::uint8_t> drawingPicture(draft::MemDb& db, const PictureRequest& q);

// The drawing as .dwg, .dxf, .akd or .pdf. `original`: the DWG or DXF it came from. Gives what there is to say about it.
std::string exportDrawingFile(draft::MemDb& db, const std::string& path, const std::string& openPath, const std::string& original);

// What a script can use, in words, for people and for coding agents that work on the command line.
std::string scriptGuide();

// Text from a model or an app, made safe to pass on: valid, on one line, no hidden characters, not too long.
std::string plainText(const std::string& s, std::size_t max = 200);

inline constexpr const char* kUndoMark = "AI: ";  // AI steps in the undo list start with this

}  // namespace ak::ai
