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
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ak {

enum class InputKind { Point, Number, Integer, Text, Choice, Objects };

enum class Persona : unsigned { Draft = 1, Model = 2, Bim = 4, All = 7 };
inline unsigned operator&(Persona a, Persona b) { return unsigned(a) & unsigned(b); }
const char* personaName(Persona p);

// An option offered beside a prompt, as on Rhino's command line: "Copy=No", "Mode=3D",
// "Number=5", or a word that does something ("XAxis"). Typed as a name, name=value, or clicked.
struct OptionSpec {
  enum Kind { Toggle, List, Number, Text, Action };
  std::string name;
  Kind kind = Toggle;
  std::string value = "No";              // the value when the command starts for the first time
  std::vector<std::string> values{"No", "Yes"};  // for Toggle and List
  bool remember = true;                  // the next run starts with the value last used
  std::string label;                     // what the option window shows; empty = the name
  std::vector<std::pair<std::string, std::string>> sameAs{};  // older names of values, still understood
  bool quiet = false;                    // accepted when typed, not listed beside the prompt (put these last)
  static OptionSpec toggle(std::string n, bool on, bool keep = true) { return {std::move(n), Toggle, on ? "Yes" : "No", {"No", "Yes"}, keep, {}}; }
  static OptionSpec list(std::string n, std::vector<std::string> v, std::string def) { return {std::move(n), List, std::move(def), std::move(v), true, {}}; }
  static OptionSpec number(std::string n, std::string def, bool keep = true) { return {std::move(n), Number, std::move(def), {}, keep, {}}; }
  static OptionSpec text(std::string n, std::string def, bool keep = true) { return {std::move(n), Text, std::move(def), {}, keep, {}}; }
  static OptionSpec action(std::string n) { return {std::move(n), Action, "", {}, false, {}}; }
  OptionSpec as(std::string l) const { OptionSpec o = *this; o.label = std::move(l); return o; }
};

class CommandContext;

struct InputSpec {
  InputKind kind = InputKind::Point;
  std::string prompt;
  std::string defaultValue;              // used when the user presses Enter; empty = required
  bool lengthDefault = false;            // the default is a real size in mm, to be given in the file's unit
  bool fixedDefault = false;             // Enter means this value, never what was answered last (a height equal to the width)
  bool asTyped = false;                  // Number: no length of the model (a size on paper, a ratio)
  double clickScale = 1;                 // Number: a click answers this many times its distance (diameter 2)
  bool repeat = false;                   // keep asking until Enter (polyline points, loft curves)
  int minCount = 1;                      // for repeat and object inputs
  int maxCount = 0;                      // repeated points: the list ends by itself at this many (0: no end)
  std::vector<std::string> choices;      // for Choice
  std::function<bool(const Object&)> filter;  // for Objects
  bool acceptEdges = false;              // Objects: an edge of a surface or solid may stand for a curve
  bool acceptSegments = false;           // Objects: with acceptEdges, one piece of a polyline or joined curve too
  bool acceptFaces = false;              // Objects: one face of a polysurface or solid may stand for a surface
  enum class MeshPart { None, Face, Edge, Vertex } meshPart = MeshPart::None;  // Objects: parts of meshes are picked, not whole ones
  bool orWhole = false;                  // Objects: with meshPart, a whole object typed or selected stands for all its parts
  // Objects: faces, edges and vertices picked beforehand or typed are taken as such (a click still takes the whole object).
  bool takesParts = false;
  bool fresh = false;                    // Objects: always asked for; what is selected already is not taken (edges to round)
  bool anyState = false;                 // Objects: hidden and locked objects may be picked too (ShowSelected, UnlockSelected)
  std::string numberOption;              // Objects: a plain number typed before anything is picked sets this option (Rhino's NextRadius)
  // Number: what clicking gives. Distance from the last point; or, with two clicks, the angle
  // between two directions from the last point (Rotate) or the ratio of two distances (Scale);
  // or OffAxis, the distance from the line through the last two points given (Taper's radii).
  enum class Measure { Distance, Angle, Ratio, OffAxis } measure = Measure::Distance;
  int onObject = -1;                     // Point: a point on the object picked at this input; a click lands on its surface
  // Point: a click means an object that passes this. It takes the one under the cursor and lands on it
  // (Trim, FilletSrf); the command reads which with pointObject. A typed point names no object.
  std::function<bool(const Object&)> onPick;
  // Number: why a value will not do (empty: it will). Asked at the prompt, so that a wrong size
  // does not lose the answers before it.
  std::function<std::string(double)> check;
  int alongFace = -1;                    // Number: the face picked at this input; a click measures along its normal
  std::function<bool(const std::vector<std::variant<std::monostate, Vec3, double, std::string, std::vector<ObjectId>, std::vector<Vec3>>>&)> when;
                                         // asked only when this says so, from the answers so far; empty = always
  // ---- used by commands that choose their prompts as they go (CommandDef::next)
  std::string key;                       // the name the answer is kept under
  std::vector<OptionSpec> options;       // offered at this prompt
  bool orNumber = false;                 // Point: a typed number is an answer too (a factor, an angle)
  std::function<Vec3(const Vec3&)> adjust;  // Point: where the picked point really goes (on an axis, in a plane)
  std::optional<std::pair<Vec3, Vec3>> alongLine;  // Point: held on this line (a point on it, its direction)
  TopoDS_Shape onShape;                  // Point: held on this curve or surface
  std::optional<Vec3> from;              // Point: the rubber band starts here, not at the last point. Number: a click measures from here
  bool typedOnly = false;                // Number: a click means nothing here (a conic's rho)
  bool rubberBand = true;                // Point: draw the line from the last point
  bool window = false;                   // show the options in a window as well (Make2D, Hatch, TextObject)
  // The last look at a result before Enter accepts it. A command line that already gave every answer goes on past it.
  bool review = false;
  // A number shown with the mouse is measured from `from` even before any point has been picked.
  bool fromAlone = false;
  std::vector<std::string> words;        // review: options that plain values set, in this order ("Loft #1 #2 enter No Straight")
  // Point: each answer is run at once and the prompt stays until Enter, as at Rhino's Trim. The
  // command's run() is not called. The answer is read under this input's key, and every step of the
  // run is one undo step when it ends. Its "Undo" option takes the last answer back.
  std::function<void(CommandContext&)> apply{};
  // Objects (cutting or boundary objects): Enter with nothing picked means every object, and a
  // double-click on a thing to work on picks it straight away (CommandSession::quickPick).
  bool quick = false;
  bool orPoint = false;                  // Objects: a typed point is an answer too (Extend without boundaries)
};

// An edge of an object, used where a command takes curves: "#5.e3" is edge 3
// (TopExp map order, 1-based) of object 5. Encoded inside an ObjectId.
// A face is "#5.f2", marked by bit 62.
constexpr int kEdgeRefShift = 40;
constexpr ObjectId kFaceRefBit = ObjectId(1) << 62;
// A mesh vertex is "#5.v7", marked by bit 61.
constexpr ObjectId kVertexRefBit = ObjectId(1) << 61;
inline ObjectId edgeRef(ObjectId object, int edge) { return object | (ObjectId(edge) << kEdgeRefShift); }
inline ObjectId faceRef(ObjectId object, int face) { return object | (ObjectId(face) << kEdgeRefShift) | kFaceRefBit; }
inline ObjectId vertexRef(ObjectId object, int vertex) { return object | (ObjectId(vertex) << kEdgeRefShift) | kVertexRefBit; }
inline bool isSubRef(ObjectId id) { return (id >> kEdgeRefShift) != 0; }
inline bool isFaceRef(ObjectId id) { return (id & kFaceRefBit) != 0; }
inline bool isVertexRef(ObjectId id) { return (id & kVertexRefBit) != 0; }
inline bool isEdgeRef(ObjectId id) { return isSubRef(id) && !isFaceRef(id) && !isVertexRef(id); }
inline ObjectId refObject(ObjectId id) { return id & ((ObjectId(1) << kEdgeRefShift) - 1); }
inline int refEdge(ObjectId id) { return int((id & ~(kFaceRefBit | kVertexRefBit)) >> kEdgeRefShift); }
inline int refFace(ObjectId id) { return refEdge(id); }
inline int refVertex(ObjectId id) { return refEdge(id); }
// The shape an id stands for: the object's shape, or one of its edges or faces.
TopoDS_Shape shapeOfRef(const Document& doc, ObjectId id);

inline bool operator==(const InputSpec& a, const InputSpec& b) {
  return a.kind == b.kind && a.key == b.key && a.prompt == b.prompt;
}

using InputValue = std::variant<std::monostate, Vec3, double, std::string, std::vector<ObjectId>, std::vector<Vec3>>;

class CommandContext;

// What a command with InputSpec::apply keeps from one answer to the next.
using RunMemory = std::map<std::string, std::vector<ObjectId>>;

// Analyses that only show something (ThicknessAnalysis) hand over a copy of the model to be
// drawn in its place, and nothing to put it away (null). With nobody taking it, as on the
// command line without windows, the coloured result goes into the model instead.
using AnalysisDisplay = std::function<void(std::shared_ptr<Document> shown)>;
void setAnalysisDisplay(AnalysisDisplay display);
const AnalysisDisplay& analysisDisplay();

// The letter that picks each option when typed alone, as the place of that letter in the option's
// name (-1 for none). An option takes its first letter if it can, else another of its letters.
std::vector<int> optionLetters(const std::vector<OptionSpec>& options);

// Forgets the options each command was last used with, so that they start from their defaults.
void forgetRememberedOptions();
// What commands were last run with (options, and the number answered at prompts that offer one), as
// settings the program keeps between runs, and taking them up again. Other keys are left alone.
std::map<std::string, std::string> rememberedSettings();
void restoreRemembered(const std::map<std::string, std::string>& settings);
using CommandFn = std::function<void(CommandContext&)>;
using OptionValues = std::map<std::string, std::string>;

// The view a command works in: what Make2D draws and what "from view" planes mean.
struct ViewInfo {
  std::string name = "Top";
  int pane = -1;                         // which of the four model views; -1 = not known, or a page or detail
  Plane screen;                          // x to the right and y up on the screen, through the view's target
  std::optional<Plane> gumball;          // the gumball's own directions, when one is showing
  bool perspective = false;
  Vec3 eye{0, 0, 1000};                  // the camera, for perspective views
  double width = 0, height = 0;          // what the view shows, at the target; 0 = not known
  double lens = 0;                       // eye to target distance for perspective views
};

// The answers given so far, by name. Commands with their own flow read them here.
class Answers {
 public:
  Answers(const Document& doc, const Plane& cplane, const std::vector<std::string>& keys,
          const std::vector<InputValue>& values, const OptionValues& options, const Plane& startCPlane,
          const ViewInfo& view)
      : doc(doc), cplane(cplane), startCPlane(startCPlane), view(view), keys_(keys), values_(values), options_(options) {}
  const Document& doc;
  const Plane& cplane;                   // of the view last clicked in; for shapes drawn from a point, of the first pick
  const Plane& startCPlane;              // where the command was started
  const ViewInfo& view;

  bool has(const std::string& key) const { return find(key) != nullptr; }
  bool isNumber(const std::string& key) const;
  bool isPoint(const std::string& key) const;
  Vec3 point(const std::string& key) const;
  Vec3 point(const std::string& key, const Vec3& otherwise) const { return isPoint(key) ? point(key) : otherwise; }
  std::vector<Vec3> points(const std::string& key) const;
  double number(const std::string& key) const;
  double number(const std::string& key, double otherwise) const { return isNumber(key) ? number(key) : otherwise; }
  std::string text(const std::string& key) const;
  std::vector<ObjectId> objects(const std::string& key) const;
  ObjectId object(const std::string& key) const;  // the first; throws when there is none yet
  // Options: the current value, "" when the option does not exist. An action is on once it was used.
  std::string opt(const std::string& name) const;
  bool on(const std::string& name) const { auto v = opt(name); return v == "Yes" || v == "On"; }
  double num(const std::string& name, double otherwise = 0) const;
  // Where an object was clicked (or typed as #5@x,y,z), for commands that care which end or side.
  std::optional<Vec3> picked(ObjectId id) const;
  // Which end of the curve given as this answer was clicked: the point there. nullopt when it was not
  // clicked (typed, selected before) or has no ends.
  std::optional<Vec3> pickedEnd(const std::string& key) const;
  // The object under the cursor at the k-th point of this answer (InputSpec::onPick); kNoObject for a typed point.
  ObjectId pointObject(const std::string& key, std::size_t k = 0) const;
  const OptionValues& options() const { return options_; }
  const std::vector<std::string>& keys() const { return keys_; }  // of the answers so far, in order

 private:
  const InputValue* find(const std::string& key) const;
  const std::vector<std::string>& keys_;
  const std::vector<InputValue>& values_;
  const OptionValues& options_;
};

// What a command would do if the cursor's point were the answer: drawn while you move the mouse.
struct CommandPreview {
  std::vector<std::pair<ObjectId, std::function<Vec3(const Vec3&)>>> moved;  // objects where they would land
  std::vector<std::pair<Vec3, Vec3>> lines;
  std::vector<TopoDS_Shape> shapes;
  std::vector<Annotation> notes;                                             // dimensions and text as they would be
  std::string label;                                                         // shown beside the cursor ("x 1.5", "45 degrees")
};

struct CommandDef {
  std::string name;
  std::vector<std::string> aliases;
  std::string help;
  std::string group = "General";
  Persona persona = Persona::All;
  std::vector<InputSpec> inputs;
  CommandFn run;
  bool modifiesDocument = true;
  // It changes the BIM model too, so scripts give it the engine they work with and can take it back.
  bool changesBim = false;
  // Commands that choose their prompts as they go: the next thing to ask, given the answers and
  // options so far; nullopt = run. `inputs` then only describes the usual path (help, tools).
  std::function<std::optional<InputSpec>(const Answers&)> next;
  std::function<void(CommandContext&, CommandPreview&)> preview;
  std::string trailingToggle;            // a Yes or No typed after the last answer sets this option
  std::vector<OptionSpec> trailing{};   // values typed after the last answer set these: Polygon 0,0 5 8
  bool keepsOnCancel = false;            // what is drawn point by point stays when the command is cancelled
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
  // The same as in Answers, by the number of the input.
  std::optional<Vec3> pickedEnd(std::size_t i) const;
  ObjectId pointObject(std::size_t i, std::size_t k = 0) const;
  void setPicks(OptionValues picks) { options_ = std::move(picks); }  // for commands with fixed prompts

  // Answers by name, for commands with CommandDef::next.
  Answers a() const { return Answers(doc_, cplane_, keys_, values_, options_, startCPlane_, view_); }
  void setFlow(std::vector<std::string> keys, OptionValues options, const Plane& startCPlane, const ViewInfo& view) {
    keys_ = std::move(keys), options_ = std::move(options), startCPlane_ = startCPlane, view_ = view;
  }
  const ViewInfo& view() const { return view_; }
  void setView(const ViewInfo& v) { view_ = v; }

  // Add a shape on the current layer and select it; returns its id.
  ObjectId addResult(const NamedShape& s, const std::string& name = "");
  // For a preview: runs on a copy of the model and shows what would be added.
  void tryOut(const std::function<void(CommandContext&)>& run, CommandPreview& out);
  std::vector<ObjectId> created;  // ids the command added
  std::vector<ObjectId> parts;    // faces, edges or vertices the command picked out for the next one
  std::string resultMessage;
  RunMemory memory;                // InputSpec::apply: kept between the answers of one run
  bool shifted = false;            // InputSpec::apply: Shift was held at the click
  // Commands that change the construction plane (nullopt = follow the view again).
  void setCPlane(std::optional<Plane> p) {
    cplaneChanged = true;
    newCPlane = p;
    if (p) cplane_ = *p;
  }
  bool cplaneChanged = false;
  std::optional<Plane> newCPlane;
  // What only the window can do with construction planes: give it to every view, or step
  // back (-1) or forward (+1) through the planes a view has had.
  bool cplaneEverywhere = false;
  int cplaneStep = 0;
  std::optional<Plane> gumball;          // GumballRelocate: where the gumball goes, and its axes

 private:
  Document& doc_;
  Plane cplane_;
  std::vector<InputValue> values_;
  std::function<void(const std::string&)> print_;
  std::vector<std::string> keys_;
  OptionValues options_;
  Plane startCPlane_;
  ViewInfo view_;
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
void registerReverseCommands(CommandRegistry& reg);    // reverse_commands.cpp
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
void registerNurbsEditCommands(CommandRegistry& reg);  // nurbs_edit_commands.cpp
void registerLayerCommands(CommandRegistry& reg);      // layer_commands.cpp
void registerLayoutCommands(CommandRegistry& reg);     // layout_commands.cpp
void registerTransformCommands(CommandRegistry& reg);  // transform_commands.cpp
void registerArrayCommands(CommandRegistry& reg);      // array_commands.cpp
void registerAnnotationCommands(CommandRegistry& reg); // annotation_commands.cpp
std::vector<Object> explodedAnnotation(const Document& doc, const Object& o);  // its lines, arrowheads and text apart
void registerHatchCommands(CommandRegistry& reg);      // hatch_commands.cpp
void registerMeshCommands(CommandRegistry& reg);       // mesh_commands.cpp
void registerSculptCommands(CommandRegistry& reg);     // sculpt_commands.cpp
void registerMeshEditCommands(CommandRegistry& reg);   // mesh_edit_commands.cpp
void registerCurveCommands(CommandRegistry& reg);      // curve_commands.cpp
void registerTrimExtendCommands(CommandRegistry& reg);  // trim_extend.cpp
void registerSolidEditCommands(CommandRegistry& reg);  // solid_edit_commands.cpp
void registerObjectCommands(CommandRegistry& reg);     // object_commands.cpp
void registerDocumentCommands(CommandRegistry& reg);   // document_commands.cpp
void registerBlockCommands(CommandRegistry& reg);      // block_commands.cpp
void registerCageCommands(CommandRegistry& reg);       // cage.cpp
void registerShapingCommands(CommandRegistry& reg);    // shaping_commands.cpp
void registerPrimitiveCommands(CommandRegistry& reg);  // primitive_commands.cpp
void registerReviewCommands(CommandRegistry& reg);     // review_commands.cpp
void registerCPlaneCommands(CommandRegistry& reg);     // cplane_commands.cpp
void registerPositionCommands(CommandRegistry& reg);   // positions.cpp
void registerLightCommands(CommandRegistry& reg);      // light_commands.cpp
std::vector<Vec3>& matchPairs();                         // PerspectiveMatch: model point, place in the view, and so on
int splitAtFolds(TopoDS_Shape& s);                   // subd_commands.cpp: faces with a fold inside come apart; how many more
void registerMoreCommands(CommandRegistry& reg);  // more_commands.cpp
void registerSubDCommands(CommandRegistry& reg);  // subd_commands.cpp
void registerAnimationCommands(CommandRegistry& reg);  // animation.cpp
void registerMeshWrapCommands(CommandRegistry& reg);   // mesh_wrap.cpp
void registerMake2DCommands(CommandRegistry& reg);     // make2d_commands.cpp

// Parse "x,y,z", "x,y", "@dx,dy,dz" (relative) or "@dist<angle" (polar, on the cplane).
std::optional<Vec3> parsePoint(const std::string& text, const Plane& cplane, const std::optional<Vec3>& last,
                               LengthUnit units = LengthUnit::Millimetre);  // the file's, for lengths typed with a unit

// A one-time help for one point, typed at a point prompt as in Rhino: Between, From, Along,
// AlongParallel, PerpFrom, TanFrom, OnCrv, OnSrf, OnPolysrf, OnMesh (POn...: until the
// command ends), Percent and NoSnap.
struct PointMod {
  enum class Kind { None, Between, From, Along, AlongParallel, PerpFrom, TanFrom, OnCurve, OnSurface, OnMesh, Percent, NoSnap };
  Kind kind = Kind::None;
  std::vector<Vec3> points;              // picked for it so far
  TopoDS_Shape shape;                    // the curve or surface it goes by
  std::vector<Vec3> marks;               // Percent: the places along the curve
  std::optional<double> percent;
  bool ready = false;                    // the next point is the command's, held or counted from
  bool persistent = false;               // POn...: stays until the command ends
  Vec3 lineAt, lineDir;                  // Along and the like: the line the next point rides
};

// Drives one command from start to finish.
// Options are remembered from one run of a command to the next; this forgets them all.
void forgetCommandOptions();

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
  // A click at a prompt with onPick: the object under the cursor and the place on it.
  Status feedPick(ObjectId id, const Vec3& p);
  // Shift held at the click about to be fed (Trim extends, Extend trims).
  void setShift(bool on) { shift_ = on; }
  // A double-click on `id` at a prompt with InputSpec::quick: it is taken off the list of cutting
  // objects, what is left on the list is used (nothing: every object) and it is picked at `p`.
  bool quickPick(ObjectId id, const Vec3& p);
  // At a prompt whose answers run at once: how many have changed the model.
  std::size_t applied() const { return memorySteps_.size(); }
  // What a click or a box gives an object prompt: groups come whole where several objects may be picked.
  // With `off` (Ctrl) they are taken off the list again. Returns the objects that went on or came off.
  std::vector<ObjectId> pickObjects(const std::vector<ObjectId>& ids, bool off = false);
  void pickedAt(ObjectId id, const Vec3& p);  // said before feedObjects: where the click met the object
  // Options at the current prompt. setOption takes a value; pressOption does what a click does
  // (flips Yes/No, moves a list on, runs an action). False when there is no such option here.
  std::vector<OptionSpec> options() const;               // with their present values
  bool setOption(const std::string& name, const std::string& value);
  bool pressOption(const std::string& name);
  // Ctrl+Z inside a command: take back the last point of a list, or press the prompt's Undo.
  // False when the prompt has nothing to take back.
  bool takeBack();
  // A selection command (SelAll, SelCrv, Invert, SelNone) used while this one runs: it does not end
  // this one, and at a prompt for several objects what it selects joins the picks. False when the
  // line is not such a command.
  bool selectInside(const std::string& line);
  // A click or the cursor, brought onto the prompt's own line, curve, surface or plane.
  Vec3 heldPoint(const Vec3& p) const;
  bool wantsOptionValue() const { return !wantOption_.empty(); }
  // How many answers were given: changes whenever the prompt moves on.
  std::size_t answered() const { return def_ && def_->next ? values_.size() : index_; }
  // What the command would make with `cursor` as the next answer. nullopt: nothing to show.
  std::optional<CommandPreview> preview(const std::optional<Vec3>& cursor);
  // Changes whenever preview() had to work something out again, so that drawings of it can be kept.
  std::uint64_t previewStamp() const { return previewStamp_; }
  // Enter: accept the default, or finish a repeating input.
  Status enter();
  // Press Enter on every remaining input that has a default (used when a whole line is scripted).
  Status finishWithDefaults();
  Status cancel();

  Status status() const { return status_; }
  // Changes when a command starts and with every answer: tells one question from the next.
  std::uint64_t stamp() const { return stamp_; }
  const CommandDef* command() const { return def_; }
  std::string prompt() const;            // e.g. "First corner of box"
  const InputSpec* currentInput() const;
  // The objects already given for input `i` (empty if it is not an object input or not given yet).
  std::vector<ObjectId> objectsGiven(int i) const;
  // Those picked so far for the present input, before Enter.
  const std::vector<ObjectId>& pendingObjects() const { return repeatObjects_; }
  std::optional<Vec3> lastPoint() const { return lastPoint_; }
  // The first reference point clicked for an angle or a scale factor, while the second is awaited.
  std::optional<Vec3> referencePoint() const { return refPoint_; }
  // What a click at p would give for the current number (distance, angle or ratio), for previews.
  std::optional<double> measured(const Vec3& p) const;
  // For a Number measured along a picked face: the middle of the face and the way out of it.
  std::optional<std::pair<Vec3, Vec3>> faceLine() const;
  // Whether a click means something at this prompt.
  bool takesClick() const;
  const std::vector<Vec3>& pendingPoints() const { return repeatPoints_; }
  std::vector<ObjectId> lastCreated() const { return created_; }
  // Faces, edges or vertices the last command picked out, once.
  std::vector<ObjectId> takeParts() { return std::exchange(parts_, {}); }
  std::string lastCommandName() const { return lastName_; }
  // After a command that set the construction plane: true once, with the new plane
  // (nullopt = the view's own plane again).
  bool takeCPlaneChange(std::optional<Plane>& plane) {
    if (!cplaneChanged_) return false;
    cplaneChanged_ = false;
    plane = newCPlane_;
    return true;
  }

  // CPlane All, Undo and Redo, once: see CommandContext.
  bool takeCPlaneEverywhere() { return std::exchange(cplaneEverywhere_, false); }
  int takeCPlaneStep() { return std::exchange(cplaneStep_, 0); }
  std::optional<Plane> takeGumball() { return std::exchange(gumball_, std::nullopt); }

  // The one-time point helps above. False from startPointMod: the word is none of them.
  bool startPointMod(const std::string& word);
  const PointMod& pointMod() const { return mod_; }
  bool pointModWantsObject() const;      // a curve, surface or mesh is to be picked for it
  // The object for it; `at`: where the click met it.
  void pointModObject(ObjectId id, const std::optional<Vec3>& at);
  // Where the help in force puts a point: on its line, curve, surface or nearest mark.
  Vec3 pointModHeld(const Vec3& p) const;
  // Point filters (.x, .y, .z, .xy, .xz, .yz, and .w... for the world): the coordinates still to come, "" when none.
  std::string filterNeeds() const;

  void setScripted(bool on) { scripted_ = on; }   // options start from their defaults, not from the last use
  void setKeepResult(bool on) { keepResult_ = on; }  // a list of commands goes on with what each one made

  Plane cplane = Plane::worldXY();
  ViewInfo view;                         // set by the app before a command starts and at each click

  // Run a command again with answers given beforehand (history). Hidden and locked
  // objects may be among them. Throws on failure; returns what it made.
  static std::vector<ObjectId> replay(Document& doc, const CommandDef& def, std::vector<InputValue> values,
                                      const Plane& cplane, std::function<void(const std::string&)> print = {});

  // Run a whole command line at once (scripts, tests). Throws on failure.
  static std::vector<ObjectId> runLine(Document& doc, const std::string& line, const Plane& cplane = Plane::worldXY(),
                                       std::function<void(const std::string&)> print = {});

 private:
  Status feedToken(const std::string& tok);
  bool askLastAgain();
  Status advance();
  void skipUnasked();
  void feedTokens(const std::vector<std::string>& toks, std::size_t first);
  Status execute();
  void meshNewShapes();
  void say(const std::string& s) { if (print_) print_(s); }
  bool refreshStep();                    // ask the command what comes next; true when there is nothing more
  bool optionToken(const std::string& tok);
  bool refusesNumber(const InputSpec& in, double value);
  bool lineAnswersAll() const;             // the prompt is a review with nothing left that a line would answer
  bool wordToken(const std::string& tok);  // review: a plain value for the next option in InputSpec::words
  std::optional<CommandPreview> freshPreview(const std::optional<InputValue>& next) const;
  void store(InputValue v);
  std::string usual(const InputSpec& in) const;   // what Enter answers
  // The plane the command works on: the first pick's for shapes drawn from a point, else the last view's.
  const Plane& workPlane() const { return heldCPlane_ ? *heldCPlane_ : cplane; }
  std::optional<InputSpec> promptAfterList() const;      // what Enter would ask next, for a list being picked
  bool fitsNextPrompt(const std::string& tok) const;     // may a word end the list and answer that prompt?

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
  std::vector<ObjectId> parts_;
  std::string lastName_;
  bool cplaneChanged_ = false;
  std::optional<Plane> newCPlane_;
  bool cplaneEverywhere_ = false;
  int cplaneStep_ = 0;
  std::optional<Plane> gumball_;
  Status status_ = Status::Idle;
  std::uint64_t stamp_ = 0;
  bool replaying_ = false;
  bool scripted_ = false;                // runLine: options start from their defaults, not from the last use
  bool keepResult_ = false;
  // Commands with their own flow.
  std::optional<InputSpec> step_;
  std::size_t wordsUsed_ = 0;            // of the review's words
  std::string previewFor_;               // the answers and options previewKept_ was made from
  std::optional<CommandPreview> previewKept_;
  std::uint64_t previewStamp_ = 0;
  std::vector<std::string> keys_;
  OptionValues options_;
  Plane startCPlane_;
  std::optional<Plane> heldCPlane_;      // where the first point of a drawn shape was picked
  bool wordsFollow_ = true;              // free words may follow a list on the same line (scripts), not typed alone
  bool moreTyped_ = false;               // more of a typed line is still to be read (CommandDef::trailing)
  bool refused_ = false;                 // the last word typed at a list was not understood
  ObjectId pointOn_ = kNoObject;         // the object under the click that feedPoint is about to take
  std::string wantOption_;               // the option whose value is typed next ("Number" then 5)
  // InputSpec::apply
  Status applyPoint(const Vec3& p);
  void takeBackApplied();
  void splitCreases(const std::vector<ObjectId>& made);
  void joinApplied();
  RunMemory memory_;
  std::vector<RunMemory> memorySteps_;   // memory_ as it was before each step that changed the model
  std::string refusedWhy_;               // the last answer that could not be applied
  bool shift_ = false;
  bool pointModToken(const std::string& tok);
  bool takePointModPoint(const Vec3& p);
  bool takeFilterPoint(Vec3& p);
  void endPointHelps();
  PointMod mod_;
  int filterNext_ = 0, filterHave_ = 0;  // x 1, y 2, z 4
  bool filterWorld_ = false;
  Vec3 filtered_;
};

std::vector<std::string> splitArgs(const std::string& line);

}  // namespace ak
