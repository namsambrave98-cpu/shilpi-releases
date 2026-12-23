// Runs the tools of tool_list.hpp on a document. The desktop app, the tests and any
// other front end supply a Host; everything the tools may do goes through it.
#pragma once

#include <akriti/ai/tool_list.hpp>
#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/graph.hpp>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace ak::ai {

// Something the AI should hear about and can put right.
struct ToolError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Who is asking. Shown to the person and written in the undo list.
struct Caller {
  std::string name = "AI";   // as the app calls itself
  std::string program;       // full path of the program that started the connection, from the operating system
  bool panel = false;        // Akriti's own AI panel
};

struct PictureRequest {
  std::string view = "perspective", style = "shaded";
  std::vector<ObjectId> ids;
  double turn = 0;
  int width = 1000, height = 700;
};

class Host {
 public:
  virtual ~Host() = default;
  virtual Document& doc() = 0;
  virtual graph::Graph& graph() = 0;
  virtual std::string filePath() const { return {}; }
  virtual bool unsaved() const { return false; }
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
  virtual void import(const std::string& path);  // anything else: adds to it
  virtual void save(const std::string& path);
};

// What a call will do to a file, for the question put to the person.
struct FileUse {
  bool write = false;
  std::string path;     // full path
  bool exists = false;  // writing replaces a file
  std::string line;     // the command line, when a command does it
  bool replacesModel = false;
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
  explicit ToolBox(Host& h) : host_(h) {}
  // Files the call would read or write. Throws ToolError for a call that is not allowed or makes no sense.
  std::vector<FileUse> files(const std::string& tool, const json& args) const;
  // Do it. `approved` holds the keys of the file uses the person said yes to; others are refused.
  ToolResult call(const std::string& tool, const json& args, const Caller& caller, const std::vector<std::string>& approved = {});
  // One line for the app's activity list, such as "ran 3 commands: drill holes".
  static std::string describe(const std::string& tool, const json& args);
  // Call every frame.
  void sync() { graphUndo_.sync(host_.doc(), host_.graph()); }

 private:
  json getModel() const;
  json listObjects(const json& a) const;
  json getObjects(const json& a) const;
  json findCommands(const json& a) const;
  json runCommands(const json& a, const Caller& c);
  json undoChange();
  json selectObjects(const json& a);
  json findNodes(const json& a) const;
  json getGraph() const;
  json editGraph(const json& a, const Caller& c);
  std::string label(const json& a, const Caller& c, const std::string& fallback) const;

  Host& host_;
  GraphUndo graphUndo_;
};

// Text from a model or an app, made safe to pass on: valid, on one line, no hidden characters, not too long.
std::string plainText(const std::string& s, std::size_t max = 200);

inline constexpr const char* kUndoMark = "AI: ";  // AI steps in the undo list start with this

}  // namespace ak::ai
