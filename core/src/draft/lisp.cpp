// The language itself: reading, evaluating, and the functions on numbers, texts and lists.
#include <akriti/draft/lisp.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace ak::draft::lisp {

// ---- values ---------------------------------------------------------------------------------------------------------
static const Value kNil;
Value Value::str(std::string s) { Value v; v.kind = Str; v.p = std::make_shared<std::string>(std::move(s)); return v; }
Value Value::set(std::vector<Id> ids) { Value v; v.kind = Set; v.p = std::make_shared<std::vector<Id>>(std::move(ids)); return v; }
Value Value::cons(Value a, Value b) { Value v; v.kind = List; v.p = std::make_shared<Cons>(std::move(a), std::move(b)); return v; }
Value Value::list(const std::vector<Value>& v) {
  Value o;
  for (std::size_t i = v.size(); i-- > 0;) o = cons(v[i], std::move(o));
  return o;
}
const Value& Value::car() const { return kind == List ? cell().a : kNil; }
const Value& Value::cdr() const { return kind == List ? cell().b : kNil; }
Cons::~Cons() {
  Value next = std::move(b);
  while (next.kind == Value::List && next.p.use_count() == 1) { Value after = std::move(next.cell().b); next = std::move(after); }
}

static std::string shown(double d) {
  char s[64];
  std::snprintf(s, sizeof s, "%.6g", d);
  if (!std::strpbrk(s, ".eni")) std::strcat(s, ".0");
  return s;
}
static void put(std::string& o, const Value& v, bool q, int deep) {
  switch (v.kind) {
    case Value::Nil: o += "nil"; break;
    case Value::Int: o += std::to_string(v.i); break;
    case Value::Real: o += shown(v.d); break;
    case Value::Str:
      if (!q) { o += v.text(); break; }
      o += '"';
      for (char c : v.text()) { if (c == '"' || c == '\\') o += '\\', o += c; else if (c == '\n') o += "\\n"; else if (c == '\t') o += "\\t"; else if (c == '\r') o += "\\r"; else o += c; }
      o += '"';
      break;
    case Value::Sym: o += v.sym->name; break;
    case Value::Fn: o += "#<SUBR " + static_cast<Function*>(v.p.get())->name + ">"; break;
    case Value::Ent: o += "<Entity name: " + std::to_string(v.i) + (v.part ? "." + std::to_string(v.part) : "") + ">"; break;
    case Value::Set: o += "<Selection set: " + std::to_string(v.ids().size()) + ">"; break;
    case Value::File: o += "#<file>"; break;
    case Value::Failure: o += "#<%catch-all-apply-error%>"; break;
    case Value::List: {
      if (deep > 200) { o += "..."; break; }
      o += '(';
      const Value* k = &v;
      for (bool first = true; k->kind == Value::List; k = &k->cell().b, first = false) { if (!first) o += ' '; put(o, k->cell().a, q, deep + 1); }
      if (k->kind != Value::Nil) o += " . ", put(o, *k, q, deep + 1);
      o += ')';
    }
  }
}
std::string printed(const Value& v, bool quoted) { std::string o; put(o, v, quoted, 0); return o; }

bool equal(const Value& a, const Value& b, double fuzz) {
  const Value *x = &a, *y = &b;
  for (;;) {
    if (x->number() && y->number()) return std::fabs(x->real() - y->real()) <= fuzz;
    if (x->kind != y->kind) return false;
    switch (x->kind) {
      case Value::Nil: return true;
      case Value::Str: return x->text() == y->text();
      case Value::Sym: return x->sym == y->sym;
      case Value::Ent: return x->i == y->i && x->part == y->part;
      case Value::List:
        if (!equal(x->cell().a, y->cell().a, fuzz)) return false;
        x = &x->cell().b, y = &y->cell().b;
        continue;
      default: return x->p == y->p;
    }
  }
}

static Error wrong(const char* kind, const Value& v) { return {std::string("bad argument type: ") + kind + " " + printed(v, true)}; }
double wantNumber(const Value& v) { if (!v.number()) throw wrong("numberp:", v); return v.real(); }
long long wantInt(const Value& v) { if (v.kind != Value::Int) throw wrong("fixnump:", v); return v.i; }
const std::string& wantStr(const Value& v) { if (v.kind != Value::Str) throw wrong("stringp", v); return v.text(); }
P2 wantPoint(const Value& v) {
  const Value &a = v.car(), &b = v.cdr().car();
  if (!a.number() || !b.number()) throw wrong("point:", v);
  return {a.real(), b.real()};
}
std::vector<Value> items(const Value& v) {
  std::vector<Value> o;
  const Value* k = &v;
  for (; k->kind == Value::List; k = &k->cell().b) o.push_back(k->cell().a);
  if (k->kind != Value::Nil) throw wrong("listp", v);
  return o;
}
static std::string upper(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }

// '#' a digit, '@' a letter, '.' neither, '*' anything, '?' one, '~' not, [abc], [~abc], ',' or, '`' the next as it is.
static bool matchOne(const char* s, const char* p, const char* pe) {
  while (p < pe) {
    if (*p == '*') {
      while (p < pe && *p == '*') ++p;
      if (p == pe) return true;
      for (;; ++s) { if (matchOne(s, p, pe)) return true; if (!*s) return false; }
    }
    if (!*s) return false;
    const auto c = static_cast<unsigned char>(*s);
    if (*p == '#') { if (!std::isdigit(c)) return false; }
    else if (*p == '@') { if (!std::isalpha(c)) return false; }
    else if (*p == '.') { if (std::isalnum(c)) return false; }
    else if (*p == '?') { while ((s[1] & 0xC0) == 0x80) ++s; }
    else if (*p == '[') {
      const char* q = p + 1;
      const bool out = q < pe && *q == '~';
      if (out) ++q;
      bool in = false;
      for (const char* from = q; q < pe && (*q != ']' || q == from); ++q) {
        if (q[0] != ']' && q + 2 < pe && q[1] == '-' && q[2] != ']') { in |= *s >= q[0] && *s <= q[2]; q += 2; }
        else in |= *s == *q;
      }
      if (q >= pe || in == out) return false;
      p = q;
    } else {
      if (*p == '`' && p + 1 < pe) ++p;
      if (*s != *p) return false;
    }
    ++s, ++p;
  }
  return !*s;
}
bool wildcard(const std::string& s, const std::string& pattern) {
  for (std::size_t a = 0; a <= pattern.size();) {
    std::size_t e = a;
    while (e < pattern.size() && pattern[e] != ',') e += pattern[e] == '`' ? 2 : 1;
    e = std::min(e, pattern.size());
    const char *p = pattern.data() + a, *pe = pattern.data() + e;
    const bool no = p < pe && *p == '~';
    if (matchOne(s.c_str(), p + no, pe) != no) return true;
    a = e + 1;
  }
  return false;
}

// ---- reading ----------------------------------------------------------------------------------------------------------
namespace {
struct Reader {
  Lisp& l;
  const std::string& s;
  std::size_t i = 0;
  void space() {
    for (;;) {
      while (i < s.size() && (static_cast<unsigned char>(s[i]) <= 32)) ++i;
      if (i < s.size() && s[i] == ';') {
        if (i + 1 < s.size() && s[i + 1] == '|') { const auto e = s.find("|;", i + 2); i = e == std::string::npos ? s.size() : e + 2; }
        else while (i < s.size() && s[i] != '\n') ++i;
      } else return;
    }
  }
  Value one(int deep) {
    space();
    if (i >= s.size()) throw Error{"malformed list on input: a closing bracket is missing"};
    if (deep > 2000) throw Error{"the brackets go too deep"};
    const char c = s[i];
    if (c == '\'') { ++i; return Value::list({Value::symbol(l.intern("QUOTE")), one(deep + 1)}); }
    if (c == ')') throw Error{"extra right paren on input"};
    if (c == '(') {
      ++i;
      std::vector<Value> v;
      Value end;
      for (;;) {
        space();
        if (i >= s.size()) throw Error{"malformed list on input: a closing bracket is missing"};
        if (s[i] == ')') { ++i; break; }
        if (s[i] == '.' && i + 1 < s.size() && std::strchr(" \t\r\n(\"", s[i + 1]) && !v.empty()) {
          ++i;
          end = one(deep + 1);
          space();
          if (i >= s.size() || s[i] != ')') throw Error{"extra dot in a list"};
          ++i;
          break;
        }
        v.push_back(one(deep + 1));
      }
      for (std::size_t k = v.size(); k-- > 0;) end = Value::cons(std::move(v[k]), std::move(end));
      return end;
    }
    if (c == '"') {
      std::string o;
      for (++i; i < s.size() && s[i] != '"'; ++i) {
        if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') continue;
        if (s[i] != '\\' || i + 1 >= s.size()) { o += s[i]; continue; }
        const char e = s[++i];
        if (e == 'n') o += '\n'; else if (e == 't') o += '\t'; else if (e == 'r') o += '\r'; else if (e == 'e') o += '\x1b';
        else if (e >= '0' && e <= '7') { int v = 0, n = 0; while (n < 3 && i < s.size() && s[i] >= '0' && s[i] <= '7') v = v * 8 + (s[i++] - '0'), ++n; --i; o += char(v); }
        else if (e == 'U' && i + 5 < s.size() && s[i + 1] == '+') o += "\\U";     // left for the text itself
        else o += e;
      }
      if (i >= s.size()) throw Error{"malformed string on input: a closing quote is missing"};
      ++i;
      return Value::str(std::move(o));
    }
    const std::size_t a = i;
    while (i < s.size() && static_cast<unsigned char>(s[i]) > 32 && !std::strchr("()'\";", s[i])) ++i;
    const std::string w = s.substr(a, i - a);
    char* e = nullptr;
    const bool digits = std::any_of(w.begin(), w.end(), [](char q) { return std::isdigit(static_cast<unsigned char>(q)); });
    if (digits && w.find_first_not_of("0123456789+-.eE") == std::string::npos) {
      const long long n = std::strtoll(w.c_str(), &e, 10);
      if (!*e && std::llabs(n) <= 2147483647LL) return Value::num(n);
      const double d = std::strtod(w.c_str(), &e);
      if (!*e) return Value::real(d);
    }
    const std::string u = upper(w);
    return u == "NIL" ? Value() : Value::symbol(l.intern(u));
  }
};
}  // namespace
std::vector<Value> Lisp::read(const std::string& code) {
  Reader r{*this, code};
  if (code.rfind("\xEF\xBB\xBF", 0) == 0) r.i = 3;
  std::vector<Value> v;
  for (r.space(); r.i < code.size(); r.space()) v.push_back(r.one(0));
  return v;
}

// ---- evaluating ---------------------------------------------------------------------------------------------------------
Symbol* Lisp::intern(std::string n) {
  auto& s = names_[n];
  if (!s) s = std::make_unique<Symbol>(), s->name = std::move(n);
  return s.get();
}
void Lisp::def(const char* name, Builtin f, int least, int most) {
  auto k = std::make_shared<Function>();
  k->name = name, k->run = f, k->least = least, k->most = most;
  Value v;
  v.kind = Value::Fn, v.p = k;
  intern(name)->value = v;
}
void Lisp::special(const char* name, Special f) {
  auto k = std::make_shared<Function>();
  k->name = name, k->special = f;
  Value v;
  v.kind = Value::Fn, v.p = k;
  intern(name)->value = v;
}

namespace {
// Names a function binds get their old values back, also when it ends in an error.
struct Bound {
  std::vector<std::pair<Symbol*, Value>> was;
  void set(Symbol* s, Value v) { was.push_back({s, std::move(s->value)}); s->value = std::move(v); }
  ~Bound() { for (std::size_t i = was.size(); i-- > 0;) was[i].first->value = std::move(was[i].second); }
};
struct Deeper { int& d; explicit Deeper(int& q) : d(q) { if (++d > 12000) { --d; throw Error{"the routine calls itself too often"}; } } ~Deeper() { --d; } };
std::shared_ptr<Function> made(Lisp& l, const std::string& name, const Value& args, const Value& body) {
  auto f = std::make_shared<Function>();
  f->name = name;
  bool local = false;
  for (auto& a : items(args)) {
    if (a.kind != Value::Sym) throw Error{"bad argument list in " + (name.empty() ? std::string("lambda") : name)};
    if (a.sym->name == "/") local = true;
    else (local ? f->locals : f->args).push_back(a.sym);
  }
  f->body = body;
  (void)l;
  return f;
}
}  // namespace
Value call(Lisp& l, const Function& f, std::vector<Value>& args) {
  if (f.run) {
    if (int(args.size()) < f.least) throw Error{"too few arguments to " + f.name};
    if (f.most >= 0 && int(args.size()) > f.most) throw Error{"too many arguments to " + f.name};
    return f.run(l, args);
  }
  if (f.special) throw Error{"bad function: " + f.name};
  if (args.size() != f.args.size()) throw Error{std::string(args.size() < f.args.size() ? "too few" : "too many") + " arguments to " + (f.name.empty() ? "a function" : f.name)};
  Bound b;
  for (std::size_t i = 0; i < args.size(); ++i) b.set(f.args[i], std::move(args[i]));
  for (auto* s : f.locals) b.set(s, {});
  const Value body = f.body;                               // it may define itself anew
  return l.program(body);
}

Value Lisp::program(const Value& forms) {
  Value r;
  for (const Value* k = &forms; k->kind == Value::List; k = &k->cell().b) r = eval(k->cell().a);
  return r;
}
Value Lisp::apply(const Value& fn, std::vector<Value> args) {
  Deeper d(depth_);
  Value f = fn;
  for (int i = 0; i < 8 && f.kind == Value::Sym; ++i) { if (!f.sym->value) throw Error{"no function definition: " + f.sym->name}; f = f.sym->value; }
  if (f.kind == Value::Fn) { const auto k = std::static_pointer_cast<Function>(f.p); return call(*this, *k, args); }
  if (f.kind == Value::List && f.car().kind == Value::Sym && f.car().sym->name == "LAMBDA") return call(*this, *made(*this, "", f.cdr().car(), f.cdr().cdr()), args);
  if (f.kind == Value::List && (f.car().kind == Value::List || !f.car())) return call(*this, *made(*this, "", f.car(), f.cdr()), args);   // (defun-q) lists
  throw Error{"bad function: " + printed(fn, true)};
}
Value Lisp::eval(const Value& v) {
  if (v.kind == Value::Sym) return v.sym->value;
  if (v.kind != Value::List) return v;
  if (stop) throw Error{"Function cancelled"};
  Deeper d(depth_);
  const Value form = v;                                    // held, whatever it does to its own list
  const Value& head = form.cell().a;
  Value f = head;
  if (head.kind == Value::Sym) {
    f = head.sym->value;
    if (f.kind == Value::Sym) f = f.sym->value;
    if (!f) throw Error{"no function definition: " + head.sym->name};
  } else if (head.kind == Value::List && !(head.car().kind == Value::Sym && head.car().sym->name == "LAMBDA")) f = eval(head);
  if (f.kind == Value::Fn) {
    const auto k = std::static_pointer_cast<Function>(f.p);
    if (k->special) return k->special(*this, form.cell().b);
    std::vector<Value> args;
    for (const Value* a = &form.cell().b; a->kind == Value::List; a = &a->cell().b) args.push_back(eval(a->cell().a));
    return call(*this, *k, args);
  }
  std::vector<Value> args;
  for (const Value* a = &form.cell().b; a->kind == Value::List; a = &a->cell().b) args.push_back(eval(a->cell().a));
  return apply(f, std::move(args));
}

// ---- the functions ----------------------------------------------------------------------------------------------------------
namespace {
using V = std::vector<Value>;
Value yes(Lisp& l, bool b) { return b ? l.True() : Value(); }
long long wrap(long long n) { return static_cast<int>(static_cast<unsigned>(static_cast<unsigned long long>(n))); }   // whole numbers have 32 bits
template <class I, class D> Value sum(const V& a, Value start, I whole, D real) {
  Value r = std::move(start);
  for (auto& q : a) {
    wantNumber(q);
    if (r.kind == Value::Int && q.kind == Value::Int) r = Value::num(wrap(whole(r.i, q.i)));
    else r = Value::real(real(r.real(), q.real()));
  }
  return r;
}
template <class C> Value ordered(Lisp& l, const V& a, C ok) {
  for (std::size_t i = 0; i + 1 < a.size(); ++i) {
    int c;
    if (a[i].kind == Value::Str && a[i + 1].kind == Value::Str) c = a[i].text().compare(a[i + 1].text());
    else { const double x = wantNumber(a[i]), y = wantNumber(a[i + 1]); c = x < y ? -1 : x > y ? 1 : 0; }
    if (!ok(c)) return {};
  }
  return l.True();
}
bool same(const V& a) {
  for (std::size_t i = 0; i + 1 < a.size(); ++i) if (!equal(a[i], a[i + 1])) return false;
  return true;
}
// CAR, CADR, CDDAR ...: the letters from the right.
template <int N> struct Path { char s[N]; constexpr Path(const char (&q)[N]) { for (int i = 0; i < N; ++i) s[i] = q[i]; } };
template <Path P> Value walk(Lisp&, V& a) {
  Value v = a[0];
  for (int i = int(sizeof P.s) - 2; i >= 0; --i) {
    if (v && v.kind != Value::List) throw wrong("listp", v);
    Value n = P.s[i] == 'A' ? v.car() : v.cdr();
    v = std::move(n);
  }
  return v;
}
template <double (*F)(double)> Value fn1(Lisp&, V& a) { return Value::real(F(wantNumber(a[0]))); }
std::size_t clampAt(const Value& v, std::size_t n) { const long long i = wantInt(v); if (i < 0) throw Error{"bad argument value: positive " + std::to_string(i)}; return std::min(std::size_t(i), n); }
std::string trimmed(std::string s, const std::string& set, bool left, bool right) {
  if (left) s.erase(0, std::min(s.find_first_not_of(set), s.size()));
  if (right) { auto e = s.find_last_not_of(set); s.erase(e == std::string::npos ? 0 : e + 1); }
  return s;
}
std::vector<std::pair<Value, std::size_t>> sorted(Lisp& l, const Value& list, const Value& less) {
  std::vector<std::pair<Value, std::size_t>> v;
  for (auto& q : items(list)) v.push_back({q, v.size()});
  // Merged by hand: a comparison of the user's own may contradict itself, which std::sort does not forgive.
  std::vector<std::pair<Value, std::size_t>> w(v.size());
  for (std::size_t n = 1; n < v.size(); n *= 2) {
    for (std::size_t a = 0; a < v.size(); a += 2 * n) {
      std::size_t i = a, m = std::min(a + n, v.size()), j = m, e = std::min(a + 2 * n, v.size()), k = a;
      while (i < m && j < e) { if (l.apply(less, {v[j].first, v[i].first})) w[k++] = v[j++]; else w[k++] = v[i++]; }
      while (i < m) w[k++] = v[i++];
      while (j < e) w[k++] = v[j++];
    }
    v.swap(w);
  }
  return v;
}
Value quoted(const Value& v) { return v; }
}  // namespace

void Lisp::print(const std::string& s) {
  for (char c : s) if (c == '\n') flush(); else if (c != '\r') line += c;
}

Lisp& Lisp::instance() { static Lisp l; return l; }

Lisp::Lisp() {
  Symbol* t = intern("T");
  t_ = Value::symbol(t);
  t->value = t_, t->fixed = true;
  intern("PI")->value = Value::real(kPi);
  intern("PAUSE")->value = Value::str("\\");

  special("QUOTE", [](Lisp&, const Value& a) { return quoted(a.car()); });
  special("FUNCTION", [](Lisp&, const Value& a) { return quoted(a.car()); });
  special("LAMBDA", [](Lisp& l, const Value& a) { Value v; v.kind = Value::Fn; v.p = made(l, "", a.car(), a.cdr()); return v; });
  special("SETQ", [](Lisp& l, const Value& a) {
    Value r;
    for (const Value* k = &a; k->kind == Value::List; k = &k->cdr().cdr()) {
      const Value& n = k->car();
      if (n.kind != Value::Sym) throw wrong("symbolp", n);
      if (n.sym->fixed) throw Error{"syntax error: " + n.sym->name + " cannot be changed"};
      if (k->cdr().kind != Value::List) throw Error{"too few arguments in SETQ"};
      r = l.eval(k->cdr().car());
      n.sym->value = r;
    }
    return r;
  });
  auto defun = [](Lisp& l, const Value& a) {
    const Value& n = a.car();
    if (n.kind != Value::Sym) throw wrong("symbolp", n);
    Value v;
    v.kind = Value::Fn;
    v.p = made(l, n.sym->name, a.cdr().car(), a.cdr().cdr());
    n.sym->value = v;
    if (n.sym->name.rfind("C:", 0) == 0 && n.sym->name.size() > 2) l.defined[n.sym->name.substr(2)] = l.source;
    return n;
  };
  special("DEFUN", defun);
  special("DEFUN-Q", defun);
  special("PROGN", [](Lisp& l, const Value& a) { return l.program(a); });
  special("IF", [](Lisp& l, const Value& a) { return l.eval(l.eval(a.car()) ? a.cdr().car() : a.cdr().cdr().car()); });
  special("COND", [](Lisp& l, const Value& a) {
    for (const Value* k = &a; k->kind == Value::List; k = &k->cell().b) if (Value v = l.eval(k->car().car())) return k->car().cdr() ? l.program(k->car().cdr()) : v;
    return Value();
  });
  special("AND", [](Lisp& l, const Value& a) { for (const Value* k = &a; k->kind == Value::List; k = &k->cell().b) if (!l.eval(k->car())) return Value(); return l.True(); });
  special("OR", [](Lisp& l, const Value& a) { for (const Value* k = &a; k->kind == Value::List; k = &k->cell().b) if (l.eval(k->car())) return l.True(); return Value(); });
  special("WHILE", [](Lisp& l, const Value& a) { Value r; while (l.eval(a.car())) { if (l.stop) throw Error{"Function cancelled"}; r = l.program(a.cdr()); } return r; });
  special("REPEAT", [](Lisp& l, const Value& a) { Value r; for (long long n = wantInt(l.eval(a.car())); n > 0; --n) r = l.program(a.cdr()); return r; });
  special("FOREACH", [](Lisp& l, const Value& a) {
    if (a.car().kind != Value::Sym) throw wrong("symbolp", a.car());
    const Value list = l.eval(a.cdr().car());
    Bound b;
    b.set(a.car().sym, {});
    Value r;
    for (const Value* k = &list; k->kind == Value::List; k = &k->cell().b) a.car().sym->value = k->car(), r = l.program(a.cdr().cdr());
    return r;
  });

  def("SET", [](Lisp&, V& a) { if (a[0].kind != Value::Sym || a[0].sym->fixed) throw wrong("symbolp", a[0]); a[0].sym->value = a[1]; return a[1]; }, 2, 2);
  def("EVAL", [](Lisp& l, V& a) { return l.eval(a[0]); }, 1, 1);
  def("APPLY", [](Lisp& l, V& a) { return l.apply(a[0], items(a[1])); }, 2, 2);
  def("READ", [](Lisp& l, V& a) { if (a.empty() || !a[0]) return Value(); auto v = l.read(wantStr(a[0])); return v.empty() ? Value() : v[0]; }, 0, 1);
  def("EXIT", [](Lisp&, V&) -> Value { throw Error{"quit / exit abort", true}; }, 0);
  def("QUIT", [](Lisp&, V&) -> Value { throw Error{"quit / exit abort", true}; }, 0);
  def("VL-LOAD-COM", [](Lisp&, V&) { return Value(); }, 0);
  def("VL-CATCH-ALL-APPLY", [](Lisp& l, V& a) {
    try { return l.apply(a[0], items(a[1])); }
    catch (const Error& e) { if (l.stop) throw; Value v = Value::str(e.what); v.kind = Value::Failure; return v; }
  }, 2, 2);
  def("VL-CATCH-ALL-ERROR-P", [](Lisp& l, V& a) { return yes(l, a[0].kind == Value::Failure); }, 1, 1);
  def("VL-CATCH-ALL-ERROR-MESSAGE", [](Lisp&, V& a) { if (a[0].kind != Value::Failure) throw wrong("error", a[0]); return Value::str(a[0].text()); }, 1, 1);

  // numbers
  def("+", [](Lisp&, V& a) { return sum(a, Value::num(0), [](long long x, long long y) { return x + y; }, [](double x, double y) { return x + y; }); }, 0);
  def("*", [](Lisp&, V& a) { return a.empty() ? Value::num(0) : sum(a, Value::num(1), [](long long x, long long y) { return x * y; }, [](double x, double y) { return x * y; }); }, 0);
  def("-", [](Lisp&, V& a) {
    if (a.empty()) return Value::num(0);
    if (a.size() == 1) { wantNumber(a[0]); return a[0].kind == Value::Int ? Value::num(wrap(-a[0].i)) : Value::real(-a[0].d); }
    Value first = a[0];
    wantNumber(first);
    return sum(V(a.begin() + 1, a.end()), first, [](long long x, long long y) { return x - y; }, [](double x, double y) { return x - y; });
  }, 0);
  def("/", [](Lisp&, V& a) {
    if (a.empty()) return Value::num(0);
    Value first = a[0];
    wantNumber(first);
    for (std::size_t i = 1; i < a.size(); ++i) if (wantNumber(a[i]) == 0) throw Error{"divide by zero"};
    return sum(V(a.begin() + 1, a.end()), first, [](long long x, long long y) { return x / y; }, [](double x, double y) { return x / y; });
  }, 0);
  def("1+", [](Lisp&, V& a) { wantNumber(a[0]); return a[0].kind == Value::Int ? Value::num(wrap(a[0].i + 1)) : Value::real(a[0].d + 1); }, 1, 1);
  def("1-", [](Lisp&, V& a) { wantNumber(a[0]); return a[0].kind == Value::Int ? Value::num(wrap(a[0].i - 1)) : Value::real(a[0].d - 1); }, 1, 1);
  def("REM", [](Lisp&, V& a) {
    for (std::size_t i = 1; i < a.size(); ++i) if (wantNumber(a[i]) == 0) throw Error{"divide by zero"};
    Value first = a.empty() ? Value::num(0) : a[0];
    return sum(V(a.begin() + (a.empty() ? 0 : 1), a.end()), first, [](long long x, long long y) { return x % y; }, [](double x, double y) { return std::fmod(x, y); });
  }, 0);
  def("GCD", [](Lisp&, V& a) { long long x = std::llabs(wantInt(a[0])), y = std::llabs(wantInt(a[1])); while (y) { const long long r = x % y; x = y, y = r; } return Value::num(x); }, 2, 2);
  def("ABS", [](Lisp&, V& a) { wantNumber(a[0]); return a[0].kind == Value::Int ? Value::num(std::llabs(a[0].i)) : Value::real(std::fabs(a[0].d)); }, 1, 1);
  def("MAX", [](Lisp&, V& a) { Value r = a[0]; bool real = false; for (auto& q : a) { if (wantNumber(q) > r.real()) r = q; real |= q.kind == Value::Real; } return real ? Value::real(r.real()) : r; }, 1);
  def("MIN", [](Lisp&, V& a) { Value r = a[0]; bool real = false; for (auto& q : a) { if (wantNumber(q) < r.real()) r = q; real |= q.kind == Value::Real; } return real ? Value::real(r.real()) : r; }, 1);
  def("FIX", [](Lisp&, V& a) { const double d = std::trunc(wantNumber(a[0])); return std::fabs(d) < 2147483648.0 ? Value::num(static_cast<long long>(d)) : Value::real(d); }, 1, 1);
  def("FLOAT", [](Lisp&, V& a) { return Value::real(wantNumber(a[0])); }, 1, 1);
  def("SQRT", [](Lisp&, V& a) { const double d = wantNumber(a[0]); if (d < 0) throw Error{"function undefined for argument: " + printed(a[0], true)}; return Value::real(std::sqrt(d)); }, 1, 1);
  def("LOG", [](Lisp&, V& a) { const double d = wantNumber(a[0]); if (d <= 0) throw Error{"function undefined for argument: " + printed(a[0], true)}; return Value::real(std::log(d)); }, 1, 1);
  def("EXP", fn1<std::exp>, 1, 1);
  def("SIN", fn1<std::sin>, 1, 1);
  def("COS", fn1<std::cos>, 1, 1);
  def("ATAN", [](Lisp&, V& a) { return Value::real(a.size() > 1 && a[1] ? std::atan2(wantNumber(a[0]), wantNumber(a[1])) : std::atan(wantNumber(a[0]))); }, 1, 2);
  def("EXPT", [](Lisp&, V& a) {
    const double r = std::pow(wantNumber(a[0]), wantNumber(a[1]));
    if (!std::isfinite(r)) throw Error{"function undefined for argument"};
    return a[0].kind == Value::Int && a[1].kind == Value::Int && a[1].i >= 0 && std::fabs(r) < 2147483648.0 ? Value::num(static_cast<long long>(r)) : Value::real(r);
  }, 2, 2);
  def("~", [](Lisp&, V& a) { return Value::num(~wantInt(a[0])); }, 1, 1);
  def("LOGAND", [](Lisp&, V& a) { long long r = -1; for (auto& q : a) r &= wantInt(q); return Value::num(a.empty() ? 0 : r); }, 0);
  def("LOGIOR", [](Lisp&, V& a) { long long r = 0; for (auto& q : a) r |= wantInt(q); return Value::num(r); }, 0);
  def("BOOLE", [](Lisp&, V& a) {
    const long long f = wantInt(a[0]);
    long long r = a.size() > 1 ? wantInt(a[1]) : 0;
    for (std::size_t i = 2; i < a.size(); ++i) { const long long y = wantInt(a[i]); r = ((f & 1) ? (r & y) : 0) | ((f & 2) ? (r & ~y) : 0) | ((f & 4) ? (~r & y) : 0) | ((f & 8) ? (~r & ~y) : 0); }
    return Value::num(wrap(r));
  }, 1);
  def("LSH", [](Lisp&, V& a) { const auto n = wantInt(a[1]); const auto u = static_cast<unsigned>(wantInt(a[0])); return Value::num(wrap(n >= 32 || n <= -32 ? 0 : n >= 0 ? u << n : u >> -n)); }, 2, 2);

  // comparing
  def("=", [](Lisp& l, V& a) { return yes(l, same(a)); }, 1);
  def("/=", [](Lisp& l, V& a) { for (std::size_t i = 0; i + 1 < a.size(); ++i) if (equal(a[i], a[i + 1])) return Value(); return l.True(); }, 1);
  def("<", [](Lisp& l, V& a) { return ordered(l, a, [](int c) { return c < 0; }); }, 1);
  def(">", [](Lisp& l, V& a) { return ordered(l, a, [](int c) { return c > 0; }); }, 1);
  def("<=", [](Lisp& l, V& a) { return ordered(l, a, [](int c) { return c <= 0; }); }, 1);
  def(">=", [](Lisp& l, V& a) { return ordered(l, a, [](int c) { return c >= 0; }); }, 1);
  def("EQ", [](Lisp& l, V& a) { return yes(l, a[0].kind == Value::List && a[1].kind == Value::List ? a[0].p == a[1].p : equal(a[0], a[1])); }, 2, 2);
  def("EQUAL", [](Lisp& l, V& a) { return yes(l, equal(a[0], a[1], a.size() > 2 ? wantNumber(a[2]) : 0)); }, 2, 3);
  def("NOT", [](Lisp& l, V& a) { return yes(l, !a[0]); }, 1, 1);
  def("NULL", [](Lisp& l, V& a) { return yes(l, !a[0]); }, 1, 1);
  def("ATOM", [](Lisp& l, V& a) { return yes(l, a[0].kind != Value::List); }, 1, 1);
  def("LISTP", [](Lisp& l, V& a) { return yes(l, !a[0] || a[0].kind == Value::List); }, 1, 1);
  def("NUMBERP", [](Lisp& l, V& a) { return yes(l, a[0].number()); }, 1, 1);
  def("ZEROP", [](Lisp& l, V& a) { return yes(l, wantNumber(a[0]) == 0); }, 1, 1);
  def("MINUSP", [](Lisp& l, V& a) { return yes(l, wantNumber(a[0]) < 0); }, 1, 1);
  def("BOUNDP", [](Lisp& l, V& a) { return yes(l, a[0].kind == Value::Sym && a[0].sym->value); }, 1, 1);
  def("VL-SYMBOLP", [](Lisp& l, V& a) { return yes(l, a[0].kind == Value::Sym); }, 1, 1);
  def("VL-CONSP", [](Lisp& l, V& a) { return yes(l, a[0].kind == Value::List); }, 1, 1);
  def("TYPE", [](Lisp& l, V& a) {
    static const char* const n[] = {"", "INT", "REAL", "STR", "SYM", "LIST", "USUBR", "ENAME", "PICKSET", "FILE", "VL-CATCH-ALL-APPLY-ERROR"};
    if (!a[0]) return Value();
    if (a[0].kind == Value::Fn && static_cast<Function*>(a[0].p.get())->run) return Value::symbol(l.intern("SUBR"));
    return Value::symbol(l.intern(n[a[0].kind]));
  }, 1, 1);

  // lists
  def("CAR", walk<"A">, 1, 1);
  def("CDR", walk<"D">, 1, 1);
  def("CAAR", walk<"AA">, 1, 1);
  def("CADR", walk<"AD">, 1, 1);
  def("CDAR", walk<"DA">, 1, 1);
  def("CDDR", walk<"DD">, 1, 1);
  def("CAAAR", walk<"AAA">, 1, 1);
  def("CAADR", walk<"AAD">, 1, 1);
  def("CADAR", walk<"ADA">, 1, 1);
  def("CADDR", walk<"ADD">, 1, 1);
  def("CDAAR", walk<"DAA">, 1, 1);
  def("CDADR", walk<"DAD">, 1, 1);
  def("CDDAR", walk<"DDA">, 1, 1);
  def("CDDDR", walk<"DDD">, 1, 1);
  def("CADDDR", walk<"ADDD">, 1, 1);
  def("CDDDDR", walk<"DDDD">, 1, 1);
  def("CADADR", walk<"ADAD">, 1, 1);
  def("CADDAR", walk<"ADDA">, 1, 1);
  def("CAADDR", walk<"AADD">, 1, 1);
  def("CDADDR", walk<"DADD">, 1, 1);
  def("CONS", [](Lisp&, V& a) { return Value::cons(a[0], a[1]); }, 2, 2);
  def("LIST", [](Lisp&, V& a) { return Value::list(a); }, 0);
  def("VL-LIST*", [](Lisp&, V& a) { Value r = a.back(); for (std::size_t i = a.size() - 1; i-- > 0;) r = Value::cons(a[i], r); return r; }, 1);
  def("APPEND", [](Lisp&, V& a) { if (a.empty()) return Value(); Value r = a.back(); for (std::size_t i = a.size() - 1; i-- > 0;) { auto v = items(a[i]); for (std::size_t k = v.size(); k-- > 0;) r = Value::cons(v[k], r); } return r; }, 0);
  def("LAST", [](Lisp&, V& a) { auto v = items(a[0]); return v.empty() ? Value() : v.back(); }, 1, 1);
  def("LENGTH", [](Lisp&, V& a) { return Value::num(static_cast<long long>(items(a[0]).size())); }, 1, 1);
  def("VL-LIST-LENGTH", [](Lisp&, V& a) { long long n = 0; const Value* k = &a[0]; for (; k->kind == Value::List; k = &k->cell().b) ++n; return *k ? Value() : Value::num(n); }, 1, 1);
  def("NTH", [](Lisp&, V& a) { long long n = wantInt(a[0]); const Value* k = &a[1]; while (n-- > 0 && *k) k = &k->cdr(); return k->car(); }, 2, 2);
  def("REVERSE", [](Lisp&, V& a) { Value r; for (auto& q : items(a[0])) r = Value::cons(q, r); return r; }, 1, 1);
  def("MEMBER", [](Lisp&, V& a) { for (const Value* k = &a[1]; k->kind == Value::List; k = &k->cell().b) if (equal(k->car(), a[0])) return *k; return Value(); }, 2, 2);
  def("ASSOC", [](Lisp&, V& a) { for (const Value* k = &a[1]; k->kind == Value::List; k = &k->cell().b) if (k->car().kind == Value::List && equal(k->car().car(), a[0])) return k->car(); return Value(); }, 2, 2);
  def("SUBST", [](Lisp&, V& a) { auto v = items(a[2]); for (auto& q : v) if (equal(q, a[1])) q = a[0]; return Value::list(v); }, 3, 3);
  def("MAPCAR", [](Lisp& l, V& a) {
    std::vector<V> in;
    std::size_t n = std::size_t(-1);
    for (std::size_t i = 1; i < a.size(); ++i) in.push_back(items(a[i])), n = std::min(n, in.back().size());
    V out;
    for (std::size_t k = 0; k < n; ++k) { V args; for (auto& q : in) args.push_back(q[k]); out.push_back(l.apply(a[0], std::move(args))); }
    return Value::list(out);
  }, 2);
  def("VL-REMOVE", [](Lisp&, V& a) { V o; for (auto& q : items(a[1])) if (!equal(q, a[0])) o.push_back(q); return Value::list(o); }, 2, 2);
  def("VL-REMOVE-IF", [](Lisp& l, V& a) { V o; for (auto& q : items(a[1])) if (!l.apply(a[0], {q})) o.push_back(q); return Value::list(o); }, 2, 2);
  def("VL-REMOVE-IF-NOT", [](Lisp& l, V& a) { V o; for (auto& q : items(a[1])) if (l.apply(a[0], {q})) o.push_back(q); return Value::list(o); }, 2, 2);
  def("VL-MEMBER-IF", [](Lisp& l, V& a) { for (Value k = a[1]; k.kind == Value::List;) { if (l.apply(a[0], {k.car()})) return k; Value n = k.cdr(); k = n; } return Value(); }, 2, 2);
  def("VL-MEMBER-IF-NOT", [](Lisp& l, V& a) { for (Value k = a[1]; k.kind == Value::List;) { if (!l.apply(a[0], {k.car()})) return k; Value n = k.cdr(); k = n; } return Value(); }, 2, 2);
  auto each = [](Lisp& l, V& a, bool every) {
    std::vector<V> in;
    std::size_t n = std::size_t(-1);
    for (std::size_t i = 1; i < a.size(); ++i) in.push_back(items(a[i])), n = std::min(n, in.back().size());
    for (std::size_t k = 0; k < n; ++k) { V args; for (auto& q : in) args.push_back(q[k]); Value r = l.apply(a[0], std::move(args)); if (every ? !r : bool(r)) return every ? Value() : r; }
    return every ? l.True() : Value();
  };
  static const auto kEach = each;
  def("VL-EVERY", [](Lisp& l, V& a) { return kEach(l, a, true); }, 2);
  def("VL-SOME", [](Lisp& l, V& a) { return kEach(l, a, false); }, 2);
  def("VL-POSITION", [](Lisp&, V& a) { long long n = 0; for (auto& q : items(a[1])) { if (equal(q, a[0])) return Value::num(n); ++n; } return Value(); }, 2, 2);
  def("VL-SORT", [](Lisp& l, V& a) { V o; for (auto& [v, i] : sorted(l, a[0], a[1])) if (o.empty() || !(o.back().number() || o.back().kind == Value::Sym) || !equal(o.back(), v)) o.push_back(v); return Value::list(o); }, 2, 2);
  def("VL-SORT-I", [](Lisp& l, V& a) { V o; for (auto& [v, i] : sorted(l, a[0], a[1])) o.push_back(Value::num(static_cast<long long>(i))); return Value::list(o); }, 2, 2);
  def("ACAD_STRLSORT", [](Lisp&, V& a) { auto v = items(a[0]); for (auto& q : v) wantStr(q); std::stable_sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.text() < y.text(); }); return Value::list(v); }, 1, 1);

  // texts
  def("STRCAT", [](Lisp&, V& a) { std::string s; for (auto& q : a) s += wantStr(q); return Value::str(s); }, 0);
  def("STRLEN", [](Lisp&, V& a) { long long n = 0; for (auto& q : a) n += static_cast<long long>(wantStr(q).size()); return Value::num(n); }, 0);
  def("SUBSTR", [](Lisp&, V& a) {
    const auto& s = wantStr(a[0]);
    const long long from = wantInt(a[1]);
    if (from < 1) throw Error{"bad argument value: positive " + std::to_string(from)};
    if (std::size_t(from) > s.size()) return Value::str("");
    return Value::str(s.substr(std::size_t(from - 1), a.size() > 2 && a[2] ? clampAt(a[2], s.size()) : std::string::npos));
  }, 2, 3);
  def("STRCASE", [](Lisp&, V& a) { return Value::str(a.size() > 1 && a[1] ? lower(wantStr(a[0])) : upper(wantStr(a[0]))); }, 1, 2);
  def("ATOI", [](Lisp&, V& a) { return Value::num(std::clamp(std::atoll(wantStr(a[0]).c_str()), -2147483647LL, 2147483647LL)); }, 1, 1);
  def("ATOF", [](Lisp&, V& a) { return Value::real(std::atof(wantStr(a[0]).c_str())); }, 1, 1);
  def("ITOA", [](Lisp&, V& a) { return Value::str(std::to_string(wantInt(a[0]))); }, 1, 1);
  def("ASCII", [](Lisp&, V& a) { const auto& s = wantStr(a[0]); return Value::num(s.empty() ? 0 : static_cast<unsigned char>(s[0])); }, 1, 1);
  def("CHR", [](Lisp&, V& a) { const long long n = wantInt(a[0]); return Value::str(n > 0 && n < 256 ? std::string(1, char(n)) : ""); }, 1, 1);
  def("WCMATCH", [](Lisp& l, V& a) { return yes(l, wildcard(wantStr(a[0]), wantStr(a[1]))); }, 2, 2);
  def("VL-STRING-SEARCH", [](Lisp&, V& a) { const auto p = wantStr(a[1]).find(wantStr(a[0]), a.size() > 2 ? clampAt(a[2], wantStr(a[1]).size()) : 0); return p == std::string::npos ? Value() : Value::num(static_cast<long long>(p)); }, 2, 3);
  def("VL-STRING-POSITION", [](Lisp&, V& a) {
    const auto& s = wantStr(a[1]);
    const char c = char(wantInt(a[0]));
    const std::size_t from = a.size() > 2 && a[2] ? clampAt(a[2], s.size()) : 0;
    const auto p = a.size() > 3 && a[3] ? s.rfind(c) : s.find(c, from);
    return p == std::string::npos ? Value() : Value::num(static_cast<long long>(p));
  }, 2, 4);
  def("VL-STRING-SUBST", [](Lisp&, V& a) {
    std::string s = wantStr(a[2]);
    const auto &to = wantStr(a[0]), &what = wantStr(a[1]);
    const auto p = what.empty() ? std::string::npos : s.find(what, a.size() > 3 ? clampAt(a[3], s.size()) : 0);
    if (p != std::string::npos) s.replace(p, what.size(), to);
    return Value::str(s);
  }, 3, 4);
  def("VL-STRING-TRANSLATE", [](Lisp&, V& a) {
    std::string s = wantStr(a[2]);
    const auto &from = wantStr(a[0]), &to = wantStr(a[1]);
    for (char& c : s) if (auto p = from.find(c); p != std::string::npos && !to.empty()) c = to[std::min(p, to.size() - 1)];
    return Value::str(s);
  }, 3, 3);
  def("VL-STRING-TRIM", [](Lisp&, V& a) { return Value::str(trimmed(wantStr(a[1]), wantStr(a[0]), true, true)); }, 2, 2);
  def("VL-STRING-LEFT-TRIM", [](Lisp&, V& a) { return Value::str(trimmed(wantStr(a[1]), wantStr(a[0]), true, false)); }, 2, 2);
  def("VL-STRING-RIGHT-TRIM", [](Lisp&, V& a) { return Value::str(trimmed(wantStr(a[1]), wantStr(a[0]), false, true)); }, 2, 2);
  def("VL-STRING->LIST", [](Lisp&, V& a) { V o; for (char c : wantStr(a[0])) o.push_back(Value::num(static_cast<unsigned char>(c))); return Value::list(o); }, 1, 3);
  def("VL-LIST->STRING", [](Lisp&, V& a) { std::string s; for (auto& q : items(a[0])) s += char(wantInt(q)); return Value::str(s); }, 1, 1);
  def("VL-STRING-ELT", [](Lisp&, V& a) { const auto& s = wantStr(a[0]); const auto i = clampAt(a[1], s.size()); if (i >= s.size()) throw Error{"bad argument value"}; return Value::num(static_cast<unsigned char>(s[i])); }, 2, 2);
  def("VL-PRINC-TO-STRING", [](Lisp&, V& a) { return Value::str(printed(a[0], false)); }, 1, 1);
  def("VL-PRIN1-TO-STRING", [](Lisp&, V& a) { return Value::str(printed(a[0], true)); }, 1, 1);
  def("VL-SYMBOL-NAME", [](Lisp&, V& a) { if (a[0].kind != Value::Sym) throw wrong("symbolp", a[0]); return Value::str(a[0].sym->name); }, 1, 1);
  def("VL-SYMBOL-VALUE", [](Lisp&, V& a) { if (a[0].kind != Value::Sym) throw wrong("symbolp", a[0]); return a[0].sym->value; }, 1, 1);

  // points
  def("POLAR", [](Lisp&, V& a) { return Value::point(draft::polar(wantPoint(a[0]), wantNumber(a[1]), wantNumber(a[2]))); }, 3, 3);
  def("DISTANCE", [](Lisp&, V& a) { return Value::real(dist(wantPoint(a[0]), wantPoint(a[1]))); }, 2, 2);
  def("ANGLE", [](Lisp&, V& a) { return Value::real(norm2pi((wantPoint(a[1]) - wantPoint(a[0])).angle())); }, 2, 2);
  def("INTERS", [](Lisp&, V& a) {
    const P2 p = wantPoint(a[0]), r = wantPoint(a[1]) - p, q = wantPoint(a[2]), s = wantPoint(a[3]) - q;
    const double d = r.cross(s);
    if (std::fabs(d) < 1e-14 * (1 + r.len() * s.len())) return Value();
    const double t = (q - p).cross(s) / d, u = (q - p).cross(r) / d;
    const bool within = a.size() < 5 || bool(a[4]);
    if (within && (t < -1e-9 || t > 1 + 1e-9 || u < -1e-9 || u > 1 + 1e-9)) return Value();
    return Value::point(p + r * t);
  }, 4, 5);

  registerDrawing(*this);
}

}  // namespace ak::draft::lisp
