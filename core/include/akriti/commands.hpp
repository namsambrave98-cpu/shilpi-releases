// Akriti core: Rhino-style typed commands.
//
// A command declares the inputs it needs (points, numbers, objects, options).
// A CommandSession collects them one by one from any source: typed text on the
// command line, clicks in a viewport, the current selection, a script or the
// radial menu. When every input is in, the command runs inside one undo step.
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace ak {

enum class InputKind { Point, Number, Integer, Text, Choice, Objects };

enum class Persona : unsigned { Draft = 1, Model = 2, Bim = 4, All = 7 };
inline unsigned operator&(Persona a, Persona b) { return unsigned(a) & unsigned(b); }
const char* personaName(Persona p);

struct InputSpec {
  InputKind kind = InputKind::Point;
  std::string prompt;
  std::string defaultValue;              // used when the user presses Enter; empty = required
  bool repeat = false;                   // keep asking until Enter (polyline points, loft curves)
  int minCount = 1;                      // for repeat and object inputs
  std::vector<std::string> choices;      // for Choice
  std::function<bool(const Object&)> filter;  // for Objects
  bool acceptEdges = false;              // Objects: an edge of a surface or solid may stand for a curve
  bool acceptFaces = false;              // Objects: one face of a polysurface or solid may stand for a surface
  bool anyState = false;                 // Objects: hidden and locked objects may be picked too (ShowSelected, UnlockSelected)
  // Number: what clicking gives. Distance from the last point; or, with two clicks, the angle
  // between two directions from the last point (Rotate) or the ratio of two distances (Scale).
  enum class Measure { Distance, Angle, Ratio } measure = Measure::Distance;
  int onObject = -1;                     // Point: a point on the object picked at this input; a click lands on its surface
  std::function<bool(const std::vector<std::variant<std::monostate, Vec3, double, std::string, std::vector<ObjectId>, std::vector<Vec3>>>&)> when;
                                         // asked only when this says so, from the answers so far; empty = always
};

// An edge of an object, used where a command takes curves: "#5.e3" is edge 3
// (TopExp map order, 1-based) of object 5. Encoded inside an ObjectId.
// A face is "#5.f2", marked by bit 62.
constexpr int kEdgeRefShift = 40;
constexpr ObjectId kFaceRefBit = ObjectId(1) << 62;
inline ObjectId edgeRef(ObjectId object, int edge) { return object | (ObjectId(edge) << kEdgeRefShift); }
inline ObjectId faceRef(ObjectId object, int face) { return object | (ObjectId(face) << kEdgeRefShift) | kFaceRefBit; }
inline bool isSubRef(ObjectId id) { return (id >> kEdgeRefShift) != 0; }
inline bool isFaceRef(ObjectId id) { return (id & kFaceRefBit) != 0; }
inline bool isEdgeRef(ObjectId id) { return isSubRef(id) && !isFaceRef(id); }
inline ObjectId refObject(ObjectId id) { return id & ((ObjectId(1) << kEdgeRefShift) - 1); }
inline int refEdge(ObjectId id) { return int((id & ~kFaceRefBit) >> kEdgeRefShift); }
inline int refFace(ObjectId id) { return refEdge(id); }
// The shape an id stands for: the object's shape, or one of its edges or faces.
TopoDS_Shape shapeOfRef(const Document& doc, ObjectId id);

using InputValue = std::variant<std::monostate, Vec3, double, std::string, std::vector<ObjectId>, std::vector<Vec3>>;

class CommandContext;
using CommandFn = std::function<void(CommandContext&)>;

struct CommandDef {
  std::string name;
  std::vector<std::string> aliases;
  std::string help;
  std::string group = "General";
  Persona persona = Persona::All;
  std::vector<InputSpec> inputs;
  CommandFn run;
  bool modifiesDocument = true;
};

// What a running command sees.
class CommandContext {
 public:
  CommandContext(Document& doc, const Plane& cplane, std::vector<InputValue> values,
                 std::function<void(const std::string&)> print)
      : doc_(doc), cplane_(cplane), values_(std::move(values)), print_(std::move(print)) {}

  Document& doc() { return doc_; }
  const Plane& cplane() const { return cplane_; }
  void print(const std::string& msg) { if (print_) print_(msg); }

  Vec3 point(std::size_t i) const;
  std::vector<Vec3> points(std::size_t i) const;
  double number(std::size_t i) const;
  int integer(std::size_t i) const { return int(std::lround(number(i))); }
  std::string text(std::size_t i) const;
  std::vector<ObjectId> objects(std::size_t i) const;
  // Shapes for an Objects input, with edge references resolved to their edges.
  std::vector<TopoDS_Shape> shapes(std::size_t i) const;
  ObjectId object(std::size_t i) const;
  bool has(std::size_t i) const;

  // Add a shape on the current layer and select it; returns its id.
  ObjectId addResult(const NamedShape& s, const std::string& name = "");
  std::vector<ObjectId> created;  // ids the command added
  std::string resultMessage;
  // Commands that change the construction plane (nullopt = follow the view again).
  void setCPlane(std::optional<Plane> p) {
    cplaneChanged = true;
    newCPlane = p;
    if (p) cplane_ = *p;
  }
  bool cplaneChanged = false;
  std::optional<Plane> newCPlane;

 private:
  Document& doc_;
  Plane cplane_;
  std::vector<InputValue> values_;
  std::function<void(const std::string&)> print_;
};

class CommandRegistry {
 public:
  static CommandRegistry& instance();
  void add(CommandDef def);
  const CommandDef* find(const std::string& nameOrAlias) const;
  std::vector<std::string> complete(const std::string& prefix, Persona persona = Persona::All) const;
  std::vector<const CommandDef*> all() const;

 private:
  std::map<std::string, CommandDef> byName_;   // lower-case name
  std::map<std::string, std::string> aliases_; // lower-case alias -> lower-case name
};

// Registers the built-in commands (called once by the core).
void registerBuiltinCommands(CommandRegistry& reg);
void registerModellingCommands(CommandRegistry& reg);  // modelling_commands.cpp
void registerSelectionCommands(CommandRegistry& reg);  // selection_commands.cpp
void registerEverydayCommands(CommandRegistry& reg);   // everyday_commands.cpp
void registerCleanupCommands(CommandRegistry& reg);    // cleanup_commands.cpp
void registerVisibilityCommands(CommandRegistry& reg); // visibility_commands.cpp
void registerHoleCommands(CommandRegistry& reg);       // hole_commands.cpp
void registerClippingCommands(CommandRegistry& reg);   // clipping_commands.cpp
void registerHistoryCommands(CommandRegistry& reg);    // history.cpp
void registerNurbsCommands(CommandRegistry& reg);      // nurbs_commands.cpp
void registerMaterialCommands(CommandRegistry& reg);   // material_commands.cpp
void registerMappingCommands(CommandRegistry& reg);    // mapping_commands.cpp
void registerLayerCommands(CommandRegistry& reg);      // layer_commands.cpp
void registerLayoutCommands(CommandRegistry& reg);     // layout_commands.cpp

// Parse "x,y,z", "x,y", "@dx,dy,dz" (relative) or "@dist<angle" (polar, on the cplane).
std::optional<Vec3> parsePoint(const std::string& text, const Plane& cplane, const std::optional<Vec3>& last);

// Drives one command from start to finish.
class CommandSession {
 public:
  enum class Status { Idle, Collecting, Done, Failed, Cancelled };

  CommandSession(Document& doc, std::function<void(const std::string&)> print = {});

  // Start a command; `rest` holds any arguments typed on the same line.
  Status start(const std::string& line);
  // Feed typed text for the current prompt (may hold several space-separated values).
  Status feedText(const std::string& text);
  Status feedPoint(const Vec3& p);
  Status feedObjects(const std::vector<ObjectId>& ids);
  // Enter: accept the default, or finish a repeating input.
  Status enter();
  // Press Enter on every remaining input that has a default (used when a whole line is scripted).
  Status finishWithDefaults();
  Status cancel();

  Status status() const { return status_; }
  const CommandDef* command() const { return def_; }
  std::string prompt() const;            // e.g. "First corner of box"
  const InputSpec* currentInput() const;
  // The objects already given for input `i` (empty if it is not an object input or not given yet).
  std::vector<ObjectId> objectsGiven(int i) const;
  std::optional<Vec3> lastPoint() const { return lastPoint_; }
  // The first reference point clicked for an angle or a scale factor, while the second is awaited.
  std::optional<Vec3> referencePoint() const { return refPoint_; }
  // What a click at p would give for the current number (distance, angle or ratio), for previews.
  std::optional<double> measured(const Vec3& p) const;
  const std::vector<Vec3>& pendingPoints() const { return repeatPoints_; }
  std::vector<ObjectId> lastCreated() const { return created_; }
  std::string lastCommandName() const { return lastName_; }
  // After a command that set the construction plane: true once, with the new plane
  // (nullopt = the view's own plane again).
  bool takeCPlaneChange(std::optional<Plane>& plane) {
    if (!cplaneChanged_) return false;
    cplaneChanged_ = false;
    plane = newCPlane_;
    return true;
  }

  Plane cplane = Plane::worldXY();

  // Run a command again with answers given beforehand (history). Hidden and locked
  // objects may be among them. Throws on failure; returns what it made.
  static std::vector<ObjectId> replay(Document& doc, const CommandDef& def, std::vector<InputValue> values,
                                      const Plane& cplane, std::function<void(const std::string&)> print = {});

  // Run a whole command line at once (scripts, tests). Throws on failure.
  static std::vector<ObjectId> runLine(Document& doc, const std::string& line, const Plane& cplane = Plane::worldXY(),
                                       std::function<void(const std::string&)> print = {});

 private:
  Status feedToken(const std::string& tok);
  Status advance();
  void skipUnasked();
  void feedTokens(const std::vector<std::string>& toks, std::size_t first);
  Status execute();
  void say(const std::string& s) { if (print_) print_(s); }

  Document& doc_;
  std::function<void(const std::string&)> print_;
  const CommandDef* def_ = nullptr;
  std::vector<InputValue> values_;
  std::size_t index_ = 0;
  std::vector<Vec3> repeatPoints_;
  std::vector<ObjectId> repeatObjects_;
  std::optional<Vec3> lastPoint_;
  std::optional<Vec3> anchor_;  // last point of an earlier command, for typed relative input
  std::optional<Vec3> refPoint_;
  std::vector<ObjectId> created_;
  std::string lastName_;
  bool cplaneChanged_ = false;
  std::optional<Plane> newCPlane_;
  Status status_ = Status::Idle;
  bool replaying_ = false;
};

std::vector<std::string> splitArgs(const std::string& line);

}  // namespace ak
