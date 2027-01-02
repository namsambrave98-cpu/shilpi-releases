// Akriti drafting: commands that talk back.
//
// A command is a coroutine: it asks for a point, a number, an option or a
// selection and goes on from there, so prompts, options in the middle of a
// command and instant results work the way draughtsmen expect. One Session
// drives it; typed text, mouse clicks, the dynamic input boxes, scripts and
// tests all feed the same Session.
#pragma once

#include <akriti/draft/db.hpp>
#include <akriti/draft/display.hpp>

#include <coroutine>
#include <exception>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ak::draft {

// ---- coroutine plumbing ------------------------------------------------------------------
template <class T>
class Task;
namespace detail {
struct PromiseBase {
  std::coroutine_handle<> next;
  std::exception_ptr error;
  std::suspend_always initial_suspend() noexcept { return {}; }
  struct Final {
    bool await_ready() noexcept { return false; }
    template <class P>
    std::coroutine_handle<> await_suspend(std::coroutine_handle<P> h) noexcept {
      return h.promise().next ? h.promise().next : std::noop_coroutine();
    }
    void await_resume() noexcept {}
  };
  Final final_suspend() noexcept { return {}; }
  void unhandled_exception() { error = std::current_exception(); }
};
template <class T>
struct Promise : PromiseBase {
  std::optional<T> value;
  Task<T> get_return_object();
  void return_value(T v) { value = std::move(v); }
};
template <>
struct Promise<void> : PromiseBase {
  Task<void> get_return_object();
  void return_void() {}
};
}  // namespace detail

template <class T = void>
class [[nodiscard]] Task {
 public:
  using promise_type = detail::Promise<T>;
  using Handle = std::coroutine_handle<promise_type>;
  Task() = default;
  explicit Task(Handle h) : h_(h) {}
  Task(Task&& o) noexcept : h_(std::exchange(o.h_, {})) {}
  Task& operator=(Task&& o) noexcept {
    if (this != &o) {
      if (h_) h_.destroy();
      h_ = std::exchange(o.h_, {});
    }
    return *this;
  }
  ~Task() { if (h_) h_.destroy(); }
  explicit operator bool() const { return bool(h_); }
  bool done() const { return !h_ || h_.done(); }
  void start() { h_.resume(); }
  void rethrow() { if (h_ && h_.promise().error) std::rethrow_exception(h_.promise().error); }
  bool await_ready() const { return false; }
  std::coroutine_handle<> await_suspend(std::coroutine_handle<> c) {
    h_.promise().next = c;
    return h_;
  }
  T await_resume() {
    rethrow();
    if constexpr (!std::is_void_v<T>) return std::move(*h_.promise().value);
  }

 private:
  Handle h_;
};
template <class T>
Task<T> detail::Promise<T>::get_return_object() { return Task<T>{std::coroutine_handle<Promise<T>>::from_promise(*this)}; }
inline Task<void> detail::Promise<void>::get_return_object() { return Task<void>{std::coroutine_handle<Promise<void>>::from_promise(*this)}; }

// ---- questions and answers -----------------------------------------------------------------
enum Want : unsigned { WantPoint = 1, WantNumber = 2, WantText = 4, WantPick = 8, WantWindow = 16, WantAngle = 32 };

using Preview = std::function<void(P2 cursor, std::vector<Entity>& out)>;

struct Ask {
  std::string prompt;                       // "Specify next point"
  std::vector<std::string> keys;            // "Close", "Undo", "Continue=No": typed by their capitals or clicked
  std::vector<std::string> quiet;           // taken when typed, but not offered
  std::string def;                          // shown in <>; Enter gives Reply::Enter
  unsigned want = WantPoint;
  std::optional<P2> base;                   // rubber band from here; distances and angles measure from here
  bool band = true;                         // draw the rubber band
  Preview preview;
  bool snaps = true;                        // false: a place inside something, not a point on it
  bool selecting = false;                   // "Select objects": pick box instead of crosshair
  bool corner = false;                      // the other corner of a box from `base`: Ortho and angles have no say
  bool loose = false;                       // `base` still moves: it is where a tangent or a perpendicular will touch
};

struct Reply {
  enum Kind { None, Point, Number, Text, Key, Enter, Pick, Window } kind = None;
  P2 p;                                     // Point; Pick: where it was picked
  double n = 0;                             // Number (angles in radians)
  std::string s;                            // Text; Key: the full option name
  Id id = 0;                                // Pick: 0 = nothing there
  std::vector<P2> poly;                     // Window
  bool crossing = false, shift = false;
  std::vector<Id> ids;                      // Pick while selecting: many at once
  bool clicked = false;                     // Number: came from a point, kept in p
  // Point: asked to touch this curve (SnapTangent, SnapPerpendicular), but what it is square to is not known yet.
  std::shared_ptr<const Entity> touch;
  unsigned touching = 0;
  // The option by its name; "Continue=No" is Continue.
  bool key(const char* k) const { return kind == Key && (s == k || (s.find('=') != std::string::npos && s.substr(0, s.find('=')) == k)); }
  explicit operator bool() const { return kind != None; }
};

struct Cancelled {};                        // thrown into a command by Esc
struct Fail : std::exception {              // ends a command with a message
  std::string m;
  explicit Fail(std::string s) : m(std::move(s)) {}
  const char* what() const noexcept override { return m.c_str(); }
};

class Session;
using CommandFn = std::function<Task<void>(Session&)>;
struct Command {
  std::string name;
  std::vector<std::string> aliases;
  std::string group, help;
  CommandFn run;
  bool edits = true;                        // false: no undo step
  bool pickFirst = true;                    // uses objects selected beforehand
};

class Commands {
 public:
  static Commands& instance();
  void add(Command c);
  void put(Command c);                      // adds it, or takes the place of the one with its name
  void drop(const std::string& name);
  const Command* find(const std::string& nameOrAlias) const;
  std::vector<const Command*> complete(const std::string& prefix, std::size_t limit = 12) const;
  const std::vector<Command>& all() const { return list_; }
  // Short forms the user made: they win over the built-in ones. An empty command takes one away.
  bool alias(const std::string& shortForm, const std::string& command);
  std::map<std::string, std::string> own;    // short form to command

 private:
  std::vector<Command> list_;
  std::map<std::string, std::size_t> by_;
};

// Objects cut or copied, with the layers, blocks and styles they need.
struct Clipboard {
  std::vector<Entity> entities;
  P2 base;
  Tables tables;
};

// What the screen has to do for a command (zoom, open a dialog, plot ...).
struct UiRequest { std::string what, arg; std::vector<P2> pts; };

class Session {
 public:
  explicit Session(Db& db, std::function<void(const std::string&)> print = {});

  // ---- driving it
  bool busy() const { return bool(task_); }
  bool start(const std::string& name);      // by name or alias; false when unknown
  void text(const std::string& s);          // a typed answer, or a command name when idle; "" = Enter
  void point(P2 p);
  void touch(P2 p, const Entity& e, unsigned kind);   // a point on a curve that settles once the other end is known
  void pick(Id id, P2 at, bool shift = false);
  void window(const std::vector<P2>& poly, bool crossing, bool shift = false);
  void enter() { text(""); }
  void give(std::vector<Id> ids, P2 at);    // objects a routine names; one, unless it is selecting
  void answer(Reply r) { resume(std::move(r)); }   // an answer to a copy of ask()
  void escape();
  // Words separated by spaces; ';' or a line end is Enter. "LINE 0,0 10,0 ;"
  void script(const std::string& s);

  const Ask* ask() const { return waiting_ ? &ask_ : nullptr; }
  std::string prompt() const;               // full text, "Specify next point or [Close/Undo]:"
  const Command* command() const { return cmd_; }
  const std::string& last() const { return last_; }
  std::string trouble;                      // why the last command ended early; empty when it did not
  bool wantsText() const { return waiting_ && (ask_.want & WantText); }
  std::vector<Entity> preview() const;      // rubber band shapes for the current cursor

  P2 cursor;                                // where the crosshair is, after snaps; gives direct distances a direction
  double pickRadius = 0;                    // half the pick box in drawing units
  std::optional<P2> lastPoint;
  unsigned oneSnap = 0;                     // object snap typed for the next point only (END, MID ...)
  bool relativeInput = false;               // dynamic input: typed coordinates after the first are relative


  // ---- selection
  std::set<Id> selection;                   // objects with grips; also what a running command has gathered
  std::vector<Id> previous;                 // last set used by a command
  std::vector<Id> created;                  // by the last command
  std::vector<std::vector<P2>> crossings;   // crossing windows of the last selection, for STRETCH
  std::vector<LayerDef> isolated;           // layers as they were before LAYISO, for LAYUNISO
  // The one object picked before the command, as if it had just been clicked; nothing when there is not exactly one.
  Reply picked();
  struct Hot { Id id; int index; };
  std::vector<Hot> hot;                     // grips being dragged, for the GRIPS command
  P2 hotAt;
  std::set<EType> kinds;                    // only these can be picked; empty = everything
  bool wanted(const Entity& e) const { return kinds.empty() || kinds.count(e.type); }
  Id pickAt(P2 p, double radius) const;     // topmost object under the pick box
  std::vector<Id> pickWindow(const std::vector<P2>& poly, bool crossing) const;
  void prune();                             // forget erased objects

  // ---- used by commands
  Db& db;
  const Tables& tables() const { return db.tables(); }
  void print(const std::string& s) { if (print_) print_(s); }
  // Someone else hears what is printed from now on; returns who did before.
  std::function<void(const std::string&)> setPrinter(std::function<void(const std::string&)> p) { return std::exchange(print_, std::move(p)); }
  Id add(Entity e, bool currentProps = true);
  void ui(UiRequest r) { requests.push_back(std::move(r)); }
  std::vector<UiRequest> requests;          // the app empties this
  std::vector<Entity> erased;               // by the last ERASE, for OOPS
  Clipboard outbox;                         // what WBLOCK is about to write
  std::shared_ptr<const Clipboard> brought; // a PDF page that was read, waiting for its place
  static Clipboard& clipboard();            // shared by every open drawing
  std::map<std::string, double> num;        // remembered values: fillet radius, offset distance ...
  std::map<std::string, std::string> str;
  // Layers new objects go to by themselves (AUTOLAYER): a command or "DIM", "TEXT", "HATCH" to a layer name.
  std::map<std::string, std::string> autoLayers;
  bool autoLayer = false;
  // ACTRECORD: what was typed and picked since, one answer a line.
  std::optional<std::string> recording;
  double remembered(const char* k, double d) const { auto i = num.find(k); return i == num.end() ? d : i->second; }

  enum How : unsigned { Plain = 0, Corner = 1, Loose = 2 };   // see Ask
  Task<Reply> askPoint(std::string prompt, std::vector<std::string> keys = {}, std::optional<P2> base = {}, Preview pv = {}, std::string def = "", unsigned how = Plain);
  // A length: a number, or the distance from `base` (or between two points when there is no base).
  Task<Reply> askDistance(std::string prompt, std::vector<std::string> keys = {}, std::optional<P2> base = {}, std::string def = "", Preview pv = {});
  Task<Reply> askAngle(std::string prompt, std::vector<std::string> keys = {}, std::optional<P2> base = {}, std::string def = "", Preview pv = {});
  Task<Reply> askNumber(std::string prompt, std::vector<std::string> keys = {}, std::string def = "");
  Task<Reply> askText(std::string prompt, std::string def = "", std::vector<std::string> keys = {});
  Task<Reply> askKey(std::string prompt, std::vector<std::string> keys, std::string def);
  Task<Reply> askEntity(std::string prompt, std::vector<std::string> keys = {}, bool windows = false, std::string def = "", Preview pv = {});
  Task<std::vector<Id>> select(std::string prompt = "Select objects", bool usePicked = true);

  struct Waiter {
    Session& s;
    Ask q;
    bool await_ready() { return false; }
    void await_suspend(std::coroutine_handle<> h);
    Reply await_resume();
  };
  Waiter ask(Ask q) { return {*this, std::move(q)}; }

  // Lengths and angles in the drawing's units.
  std::string len(double v) const;
  std::string ang(double radians) const;
  std::string pt(P2 p) const;
  std::string color(const Entity& e) const;
  // The four corners of a box along the axes of the current UCS.
  std::vector<P2> rect(P2 a, P2 c) const { const auto& u = tables().ucs; P2 p = u.local(a), q = u.local(c); return {a, u.world({q.x, p.y}), c, u.world({p.x, q.y})}; }
  // The answer to an angle that is a direction in the drawing: typed ones count from the X of the current UCS.
  double direction(const Reply& r, double otherwise) const { return r.kind != Reply::Number ? tables().ucs.angle + otherwise : r.clicked ? r.n : r.n + tables().ucs.angle; }

 private:
  struct Noted;
  int depth_ = 0;
  void resume(Reply r);
  void finish();
  void tell();
  std::optional<P2> typedPoint(const std::string& s, const std::optional<P2>& from, bool relative) const;
  bool matchKey(const std::string& t, std::string& key) const;

  std::function<void(const std::string&)> print_;
  Task<void> task_;
  const Command* cmd_ = nullptr;
  Command current_;
  std::string last_;
  std::shared_ptr<const Entity> touch_;
  unsigned touching_ = 0;
  Ask ask_;
  bool waiting_ = false, cancel_ = false, running_ = false;
  std::coroutine_handle<> handle_;
  Reply reply_;
};

// ---- numbers as drawings write them ----------------------------------------------------------
// 12.5, 1/2, 5'6", 5'-6 1/2", 3'
std::optional<double> parseLength(const std::string& s);
// Which unit lengths typed with a unit are turned into: millimetres in one unit of the drawing.
double setLengthUnit(double mmPerUnit);  // returns the one before
// A sum such as 2*(width+18): numbers, feet and inches, sqrt, sin and so on, and the names `known` gives a value for.
std::optional<double> workOutSum(const std::string& s, const std::function<std::optional<double>(const std::string&)>& known = {});
std::optional<double> parseAngle(const std::string& s);     // degrees (or 45d30'15"), result in radians
std::string formatLength(double v, int lunits, int prec, bool zeroTrail = false);
std::string formatAngle(double radians, int aunits, int prec);
// x,y   @dx,dy   @d<a   d<a   #x,y (absolute when input is relative)
std::optional<P2> parsePoint(const std::string& s, const std::optional<P2>& last, bool relative);

void registerDraw(Commands& c);
void registerModify(Commands& c);
void registerLayers(Commands& c);
void registerAnnotate(Commands& c);
void registerBlocks(Commands& c);
void registerInquiry(Commands& c);
void registerView(Commands& c);
void registerLayout(Commands& c);
void registerMore(Commands& c);
void registerHatch(Commands& c);
void registerReferences(Commands& c);
void registerShapes(Commands& c);
void registerExtras(Commands& c);
void registerNest(Commands& c);
void registerPdf(Commands& c);
void registerFields(Commands& c);
void registerSpell(Commands& c);
void registerConstraints(Commands& c);
void registerLisp(Commands& c);
// The objects of a page into a drawing. `scale`: how much larger they get, for their dashes.
void putPage(Db& db, const Clipboard& page, const Xform& m, double scale);

// What an object comes apart into, one level down. Empty: it does not.
std::vector<Entity> brokenUp(const Session& s, const Entity& e);
// Asks where a table goes and draws it. Cells are separated by tabs, rows by line ends.
Task<> placeTable(Session& s, std::string cells);

// Settings by their well-known names, for SETVAR and the settings window.
struct Variable {
  std::string name, help;
  std::function<std::string(Session&)> get;
  std::function<bool(Session&, const std::string&)> set;   // false: not a value it takes
};
const std::vector<Variable>& variables();
const Variable* variable(const std::string& name);

// Two drawings in one: what is the same in grey, what only `a` has in red, what only `b` has in green, with a box
// round each place that differs. Returns how many objects are only in each.
std::pair<std::size_t, std::size_t> compareDrawings(MemDb& out, const MemDb& a, const MemDb& b);

// Bring the layers, line types, styles and blocks that `e` uses from one drawing into another.
void adoptTables(Tables& into, const Tables& from, const std::vector<Entity>& e);

}  // namespace ak::draft
