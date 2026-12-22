// AutoLISP routines: Akriti's own reader and evaluator for the common part of the language.
//
// A routine runs on a thread of its own, but never at the same time as the rest: it works while the drawing side
// waits, and waits while a question is open. So (getpoint) can stop in the middle of a routine and Escape can end it.
// Not here: compiled files (FAS, VLX, ARX), dialog boxes in DCL, and most of the ActiveX functions (vla-...).
#pragma once

#include <akriti/draft/engine.hpp>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ak::draft::lisp {

struct Cons;
struct Function;
struct Symbol;
struct Stream;

struct Value {
  enum Kind { Nil, Int, Real, Str, Sym, List, Fn, Ent, Set, File, Failure } kind = Nil;
  int part = 0;                                            // Ent: 0 the object, 1.. its attributes
  union { long long i = 0; double d; Symbol* sym; } ;
  std::shared_ptr<void> p;                                 // what the rest points to

  Value() {}
  static Value num(long long n) { Value v; v.kind = Int; v.i = n; return v; }
  static Value real(double n) { Value v; v.kind = Real; v.d = n; return v; }
  static Value str(std::string s);
  static Value symbol(Symbol* s) { Value v; v.kind = Sym; v.sym = s; return v; }
  static Value cons(Value a, Value b);
  static Value list(const std::vector<Value>& v);
  static Value point(P2 q) { return list({real(q.x), real(q.y), real(0)}); }
  static Value ent(Id id, int part = 0) { Value v; v.kind = Ent; v.i = static_cast<long long>(id); v.part = part; return v; }
  static Value set(std::vector<Id> ids);
  explicit operator bool() const { return kind != Nil; }
  bool number() const { return kind == Int || kind == Real; }
  double real() const { return kind == Int ? double(i) : d; }
  const std::string& text() const { return *static_cast<const std::string*>(p.get()); }
  std::vector<Id>& ids() const { return *static_cast<std::vector<Id>*>(p.get()); }
  Cons& cell() const { return *static_cast<Cons*>(p.get()); }
  const Value& car() const;                                // nil for anything but a list
  const Value& cdr() const;
};
struct Cons {
  Value a, b;
  Cons(Value x, Value y) : a(std::move(x)), b(std::move(y)) {}
  ~Cons();                                                 // long lists come apart without recursion
};
struct Symbol { std::string name; Value value; bool fixed = false; };

struct Error { std::string what; bool quiet = false; };   // quiet: (exit), (quit)

class Lisp;
using Builtin = Value (*)(Lisp&, std::vector<Value>&);
using Special = Value (*)(Lisp&, const Value& args);
struct Function {
  std::string name;
  Builtin run = nullptr;
  Special special = nullptr;
  int least = 0, most = -1;                                // arguments of a built-in one
  std::vector<Symbol*> args, locals;
  Value body;
};

std::string printed(const Value& v, bool quoted);         // as (prin1) or (princ) show it
bool equal(const Value& a, const Value& b, double fuzz = 0);
bool wildcard(const std::string& s, const std::string& pattern);   // WCMATCH

// The names and functions, shared by every drawing.
class Lisp {
 public:
  static Lisp& instance();

  Symbol* intern(std::string name);
  std::vector<Value> read(const std::string& code);        // throws Error
  Value eval(const Value& v);
  Value apply(const Value& f, std::vector<Value> args);
  Value program(const Value& forms);                       // one after another, the last one's value
  Value True() const { return t_; }
  void def(const char* name, Builtin f, int least, int most = -1);
  void special(const char* name, Special f);

  // While a routine runs.
  struct Host;                                             // see lisp_draw.cpp
  Host* host = nullptr;
  std::atomic<bool> stop{false};
  std::string folder;                                      // of the file being loaded
  std::string source;
  std::map<std::string, std::string> defined;              // commands made by (defun c:...) and the file they came from
  std::string line;                                        // printed so far, without its line end
  void print(const std::string& s);
  void flush();

 private:
  Lisp();
  std::unordered_map<std::string, std::unique_ptr<Symbol>> names_;
  Value t_;
  int depth_ = 0;
  friend Value call(Lisp&, const Function&, std::vector<Value>&);
};

void registerDrawing(Lisp& l);

double wantNumber(const Value& v);                         // these throw "bad argument type"
long long wantInt(const Value& v);
const std::string& wantStr(const Value& v);
P2 wantPoint(const Value& v);
std::vector<Value> items(const Value& v);                  // of a list

}  // namespace ak::draft::lisp

namespace ak::draft {

// Run code, or one of the commands it defined, as a command of the session. Its changes are one step to undo.
Task<> runLisp(Session& s, std::string code, std::string file);
Task<> runLispCommand(Session& s, std::string name);

// Script files that were loaded: a .lsp gives the commands it defines, a .scr a command of its own name.
struct LoadedScript { std::string path; std::vector<std::string> commands; bool atStart = false; std::string trouble; };
class Scripts {
 public:
  static Scripts& instance();
  std::vector<LoadedScript> files;
  // Loads it, or again when it was. `text` its contents.
  LoadedScript& load(Session& s, const std::string& path, const std::string& text);
  void forget(std::size_t i);                              // its commands go too
  std::string write() const;                               // the list, to keep between runs
  static std::vector<std::pair<std::string, bool>> read(const std::string& t);   // path, and whether to load it at the start
};

}  // namespace ak::draft
