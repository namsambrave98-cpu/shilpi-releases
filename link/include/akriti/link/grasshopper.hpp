// Akriti link: running Grasshopper definitions in the Rhino on this computer.
//
// Grasshopper stays where it is, inside Rhino. A small Grasshopper plug-in
// (tools/grasshopper) connects to Akriti over a connection that never leaves this
// computer. Akriti shows the definition's sliders and other inputs, sends curves and
// surfaces from the model, and places what the definition makes in the model, updated
// each time Grasshopper solves. The messages are described in docs/GRASSHOPPER.md.
//
// Nothing here needs Rhino to build or to run: without it the link just waits.
#pragma once

#include <akriti/document.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ak::link {

inline constexpr int kGrasshopperProtocol = 1;
// User text on an object that a definition keeps up to date.
inline constexpr const char* kLiveKey = "grasshopper.live";
inline constexpr const char* kLivePathKey = "grasshopper.path";

struct GhInput {
  enum class Kind { Number, Integer, Toggle, Choice, Text, Geometry };
  std::string id;
  std::string name;
  std::string group;          // the Grasshopper group it sits in, as a heading
  Kind kind = Kind::Number;
  bool marked = false;        // set up as an input on purpose (RH_IN group or a Get component)
  bool slider = false;        // Number and Integer: min and max count
  double value = 0, min = 0, max = 0;
  int decimals = 3;
  bool on = false;            // Toggle
  std::string text;           // Text
  std::vector<std::string> choices;
  int choice = 0;
  std::string accepts;        // Geometry: "point", "curve", "surface", "polysurface" or "any"
  int own = 0;                // Geometry: how many items the definition has of its own

  // Set from Akriti:
  bool touched = false;             // its value was changed here
  std::vector<ObjectId> objects;    // Geometry: objects of the model it takes
};

struct GhOutput {
  std::string id;
  std::string name;
  std::string source;         // the component it belongs to
  bool marked = false;        // set up as an output on purpose
  bool shown = true;
  int count = 0;              // items in the last solution
};

struct GhNote {
  enum class Level { Remark, Warning, Error } level = Level::Remark;
  std::string where;
  std::string text;
};

struct GhValue {
  std::string name;
  std::vector<std::string> lines;
};

struct GhDocument {
  std::string id, name, path;
};

struct GhDefinition {
  std::string id, name, path;
  std::vector<GhInput> inputs;
  std::vector<GhOutput> outputs;
  std::vector<std::string> other;  // inputs that can only be changed in Grasshopper
};

class GrasshopperLink {
 public:
  enum class State { Off, Waiting, Connected };

  GrasshopperLink();
  ~GrasshopperLink();
  GrasshopperLink(const GrasshopperLink&) = delete;
  GrasshopperLink& operator=(const GrasshopperLink&) = delete;

  // Start waiting for Grasshopper (throws std::runtime_error when the system refuses), or stop.
  void start();
  void stop();
  State state() const;
  std::string program() const;   // "Rhino 9.1.26315", once connected
  int port() const;

  // Call often (every frame): takes in what Grasshopper sent, sends inputs that changed and
  // places new results in the document. True when anything the user can see changed.
  bool update(Document& doc);

  // Definitions open in Grasshopper, and the one Akriti is working with.
  const std::vector<GhDocument>& documents() const { return documents_; }
  const GhDefinition* definition() const { return attached_ ? &definition_ : nullptr; }
  bool solving() const;          // an input went out and its result is not back yet
  double lastSolveMs() const { return solveMs_; }
  const std::vector<GhNote>& notes() const { return notes_; }
  const std::vector<GhValue>& values() const { return values_; }
  std::string error() const { return error_; }
  int notShown() const { return skipped_; }  // items of kinds Akriti cannot show yet (meshes)

  void open(const std::string& path);          // a .gh or .ghx file on this computer
  void attach(const std::string& documentId);  // a definition already open in Grasshopper
  void detach(Document& doc, bool removeResult);

  void setNumber(const std::string& input, double value);
  void setToggle(const std::string& input, bool on);
  void setChoice(const std::string& input, int index);
  void setText(const std::string& input, const std::string& text);
  // Objects of the model an input takes; none = back to the definition's own geometry.
  // Returns a sentence to show when some could not be used.
  std::string setObjects(const Document& doc, const std::string& input, const std::vector<ObjectId>& ids);
  void setShown(const std::string& output, bool shown);
  void solveAgain();

  GhInput* input(const std::string& idOrName);

  // Turns the live result into ordinary objects on the current layer; the live ones stay. Returns them.
  std::vector<ObjectId> bake(Document& doc);

  // A model that used a definition remembers which one: its path, or empty.
  static std::string rememberedPath(const Document& doc);
  // Call when the app opens another model or starts a new one.
  void documentReplaced();

 private:
  struct Net;
  struct Incoming;
  struct LiveItem {
    std::string output, path;
    int index = 0;
    std::string name;
    NamedShape shape;
  };
  void take(Incoming& m, Document& doc);
  void sendInputs(const Document& doc);
  void place(Document& doc);
  void remember(Document& doc);
  void recall(const Document& doc);
  void clearDefinition();

  std::unique_ptr<Net> net_;
  std::vector<GhDocument> documents_;
  GhDefinition definition_;
  bool attached_ = false;
  bool recalled_ = false;
  std::string wantPath_;                      // opened from here: attach when it appears

  std::set<std::string> dirty_;               // inputs waiting to be sent
  std::map<std::string, std::map<ObjectId, std::uint64_t>> sentRevisions_;
  std::uint64_t serial_ = 0, applied_ = 0;
  std::chrono::steady_clock::time_point lastSend_{};
  std::uint64_t seenChange_ = ~std::uint64_t(0), seenRestore_ = 0;

  std::vector<LiveItem> live_;
  std::vector<GhNote> notes_;
  std::vector<GhValue> values_;
  std::string error_;
  double solveMs_ = 0;
  int skipped_ = 0;
};

}  // namespace ak::link
