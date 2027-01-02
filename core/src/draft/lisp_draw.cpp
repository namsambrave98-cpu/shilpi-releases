// AutoLISP and the drawing: questions, commands, objects as lists of codes, settings, files.
#include <akriti/draft/lisp.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#endif

namespace ak::draft::lisp {

using V = std::vector<Value>;
using Strs = std::vector<std::string>;

struct Stream { std::fstream f; };

namespace {
std::string upper(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }
std::filesystem::path u8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string str(const std::filesystem::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string exact(double d) { char b[40]; std::snprintf(b, sizeof b, "%.15g", d); return b; }

// What a routine wants from the person.
struct Wish {
  enum Kind { Done, Point, Corner, Dist, Angle, Number, Text, Key, Entity, Select, Forward } kind = Done;
  std::string prompt, def;
  Strs keys;
  std::optional<P2> base;
  Ask ask;
};
struct Answer { Reply r; std::vector<Id> ids; bool refused = false; };

// A thread with room for routines that call themselves, which the ones of the standard library do not offer.
class Thread {
 public:
  explicit Thread(std::function<void()> f) : f_(std::move(f)) {
    constexpr std::size_t room = 256u << 20;
#if defined(_WIN32)
    h_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, unsigned(room), [](void* p) -> unsigned { static_cast<Thread*>(p)->f_(); return 0; }, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
    ok_ = h_ != nullptr;
#else
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, room);
    ok_ = pthread_create(&h_, &a, [](void* p) -> void* { static_cast<Thread*>(p)->f_(); return nullptr; }, this) == 0;
    pthread_attr_destroy(&a);
#endif
  }
  ~Thread() {
    if (!ok_) return;
#if defined(_WIN32)
    WaitForSingleObject(h_, INFINITE);
    CloseHandle(h_);
#else
    pthread_join(h_, nullptr);
#endif
  }
  bool ok() const { return ok_; }

 private:
  std::function<void()> f_;
  bool ok_ = false;
#if defined(_WIN32)
  HANDLE h_ = nullptr;
#else
  pthread_t h_{};
#endif
};
}  // namespace

struct Lisp::Host {
  Session& s;                                              // the one the person sees
  Session inner;                                           // runs what (command ...) says
  MemDb* mem;
  std::mutex m;
  std::condition_variable cv;
  enum { Working, Asking, Answered, Over } state = Working;
  Wish want;
  Answer answer;
  bool refusing = false;                                   // after Escape
  // INITGET, for the next question only
  int bits = 0;
  Strs keys;
  P2 pickedAt;
  std::map<std::string, std::size_t> at;                   // TBLNEXT
  std::optional<Entity> poly;                              // ENTMAKE of the old kind: POLYLINE, VERTEX ..., SEQEND
  std::optional<BlockDef> block;
  static std::map<std::string, Value>& vars() { static std::map<std::string, Value> v; return v; }   // settings only routines care about

  explicit Host(Session& q) : s(q), inner(q.db, [&q](const std::string& t) { q.print(t); }), mem(dynamic_cast<MemDb*>(&q.db)) {
    inner.num = q.num, inner.str = q.str, inner.lastPoint = q.lastPoint, inner.previous = q.previous, inner.cursor = q.cursor, inner.pickRadius = q.pickRadius;
  }
  // The routine's side: hands over and sleeps until there is an answer.
  Answer ask(Wish w) {
    Lisp::instance().flush();
    std::unique_lock k(m);
    want = std::move(w);
    state = Asking;
    cv.notify_all();
    cv.wait(k, [&] { return state == Answered; });
    state = Working;
    if (Lisp::instance().stop) throw Error{"Function cancelled"};
    if (answer.refused) { if (!std::exchange(refusing, true)) throw Error{"Function cancelled"}; return {}; }
    return std::move(answer);
  }
  void trouble(const std::string& t) { s.print("; error: " + t); inner.str["lisptrouble"] = t; }
  void over() { std::lock_guard k(m); state = Over; cv.notify_all(); }
};

namespace {
Lisp::Host& host(Lisp& l) { if (!l.host) throw Error{"no drawing is open"}; return *l.host; }
Value yes(Lisp& l, bool b) { return b ? l.True() : Value(); }
P2 toWorld(Lisp& l, const Value& v) { return host(l).s.tables().ucs.world(wantPoint(v)); }
Value fromWorld(Lisp& l, P2 p) { return Value::point(host(l).s.tables().ucs.local(p)); }

// "\nPick a corner [Yes/No] <12>: " becomes the question, and what Enter gives.
Wish question(Lisp::Host& h, Wish::Kind kind, std::string p) {
  Wish w;
  w.kind = kind;
  if (auto e = p.find_last_of('\n'); e != std::string::npos && p.find_first_not_of(" \r\n", e) != std::string::npos) {
    Lisp::instance().print(p.substr(0, e + 1));
    p = p.substr(e + 1);
  }
  auto trim = [&] { while (!p.empty() && (p.back() == ' ' || p.back() == ':' || p.back() == '\n' || p.back() == '\r')) p.pop_back(); };
  while (!p.empty() && (p[0] == '\n' || p[0] == ' ' || p[0] == '\r')) p.erase(0, 1);
  trim();
  if (!p.empty() && p.back() == '>') if (auto a = p.rfind('<'); a != std::string::npos) w.def = p.substr(a + 1, p.size() - a - 2), p.erase(a), trim();
  if (!h.keys.empty()) if (auto a = p.rfind('['); a != std::string::npos && p.back() == ']') { p.erase(a); trim(); if (p.size() > 3 && p.compare(p.size() - 3, 3, " or") == 0) p.erase(p.size() - 3); }
  w.prompt = p.empty() ? "Answer" : p;
  w.keys = h.keys;
  return w;
}
// Points and texts of (getpoint) and its kind come in either order.
struct Given { std::optional<P2> base; std::string prompt; };
Given given(Lisp& l, const V& a) {
  Given g;
  for (auto& q : a) if (q.kind == Value::Str) g.prompt = q.text(); else if (q.kind == Value::List) g.base = toWorld(l, q); else if (q) wantStr(q);
  return g;
}
// Asks until the answer is one that INITGET allows. Nothing: Enter.
template <class F> Value answered(Lisp& l, Wish::Kind kind, const Given& g, const char* def, F&& use) {
  auto& h = host(l);
  const int bits = std::exchange(h.bits, 0);
  Wish w = question(h, kind, g.prompt.empty() ? def : g.prompt);
  h.keys.clear();
  w.base = g.base;
  for (;;) {
    const Answer a = h.ask(w);
    if (h.refusing) return {};
    if (a.r.kind == Reply::Key) return Value::str(a.r.s);
    if (a.r.kind == Reply::Enter || a.r.kind == Reply::None) { if (bits & 1) { h.s.print("An answer is needed here."); continue; } return {}; }
    Value v = use(a.r);
    if (v.number() && (bits & 2) && v.real() == 0) { h.s.print("It cannot be zero."); continue; }
    if (v.number() && (bits & 4) && v.real() < 0) { h.s.print("It cannot be below zero."); continue; }
    if (v) return v;
  }
}

// ---- objects as lists of codes ---------------------------------------------------------------------------------------
using Codes = std::vector<std::pair<int, Value>>;
Value xy(P2 p) { return Value::point(p); }
const char* codeName(EType t) { return typeName(t); }

Codes codes(Lisp& l, Id id, int part, bool all) {
  Codes c;
  const auto& db = host(l).s.db;
  const Entity* e = db.get(id);
  if (!e) return c;
  auto add = [&](int n, Value v) { c.push_back({n, std::move(v)}); };
  auto S = [](const std::string& s) { return Value::str(s); };
  auto N = [](double d) { return Value::real(d); };
  auto I = [](long long n) { return Value::num(n); };
  const bool attribute = part > 0 && std::size_t(part) <= e->attribs.size(), end = part > 0 && !attribute;
  add(0, S(attribute ? "ATTRIB" : end ? "SEQEND" : codeName(e->type)));
  if (!e->handle.empty()) add(5, S(e->handle));
  if (!e->space.empty() || all) add(67, I(e->space.empty() ? 0 : 1));
  add(410, S(e->space.empty() ? "Model" : e->space));
  add(8, S(e->props.layer));
  if (all || !sameName(e->props.linetype, "ByLayer")) add(6, S(upper(e->props.linetype)));
  if (all || e->props.color != kByLayer) add(62, I(e->props.color));
  if (e->props.trueColor) add(420, I(*e->props.trueColor));
  if (all || e->props.ltscale != 1) add(48, N(e->props.ltscale));
  if (all || e->props.lineweight != kLwByLayer) add(370, I(e->props.lineweight));
  if (end) return c;
  if (attribute) {
    auto& a = e->attribs[std::size_t(part - 1)];
    add(10, xy(a.pos)); add(40, N(a.height)); add(1, S(a.value)); add(2, S(a.tag)); add(70, I(0)); add(50, N(a.rotation)); add(7, S("Standard"));
    return c;
  }
  auto raw = [&](bool m) { return e->raw.empty() || plainText(e->raw, m) != e->text ? rawText(e->text, m, false) : e->raw; };
  switch (e->type) {
    case EType::Line: add(10, xy(e->p(0))); add(11, xy(e->p(1))); break;
    case EType::Ray:
    case EType::XLine: add(10, xy(e->p(0))); add(11, xy((e->p(1) - e->p(0)).unit())); break;
    case EType::Point: add(10, xy(e->p())); break;
    case EType::Circle: add(10, xy(e->p())); add(40, N(e->radius)); break;
    case EType::Arc: add(10, xy(e->p())); add(40, N(e->radius)); add(50, N(norm2pi(e->a0))); add(51, N(norm2pi(e->a1))); break;
    case EType::Ellipse: add(10, xy(e->p())); add(11, xy(e->major)); add(40, N(e->ratio)); add(41, N(e->a0)); add(42, N(e->a1)); break;
    case EType::Solid: for (int i = 0; i < 4; ++i) add(10 + i, xy(e->p(std::min<std::size_t>(std::size_t(i), e->v.empty() ? 0 : e->v.size() - 1)))); break;
    case EType::Polyline:
    case EType::Wipeout:
      add(90, I(static_cast<long long>(e->v.size()))); add(70, I(e->closed ? 1 : 0)); add(43, N(e->v.empty() ? 0 : e->v[0].w0)); add(38, N(0));
      for (auto& v : e->v) { add(10, Value::list({Value::real(v.p.x), Value::real(v.p.y)})); add(40, N(v.w0)); add(41, N(v.w1)); add(42, N(v.bulge)); }
      break;
    case EType::Spline:
      add(70, I((e->closed ? 1 : 0) | 8)); add(71, I(e->degree)); add(72, I(static_cast<long long>(e->knots.size()))); add(73, I(static_cast<long long>(e->v.size()))); add(74, I(static_cast<long long>(e->fit.size())));
      for (double k : e->knots) add(40, N(k));
      for (auto& v : e->v) add(10, xy(v.p));
      for (auto& p : e->fit) add(11, xy(p));
      break;
    case EType::Text: {
      const int col = e->attach ? (e->attach - 1) % 3 : 0, row = e->attach ? 3 - (e->attach - 1) / 3 : 0;
      P2 low = e->p();
      if (e->attach) { const auto q = layoutText(*e, db.tables()); if (!q.lines.empty()) low = q.place({q.lines[0].x, q.lines[0].y}); }
      add(10, xy(low)); add(40, N(e->height)); add(1, S(raw(false))); add(50, N(e->rotation)); add(41, N(e->widthFactor)); add(51, N(0)); add(7, S(e->style)); add(71, I(0)); add(72, I(col)); add(11, xy(e->attach ? e->p() : P2{})); add(73, I(row));
      break;
    }
    case EType::MText: add(10, xy(e->p())); add(40, N(e->height)); add(41, N(e->boxWidth)); add(71, I(e->attach)); add(72, I(5)); add(1, S(raw(true))); add(7, S(e->style)); add(50, N(e->rotation)); break;
    case EType::Insert: if (!e->attribs.empty()) add(66, I(1)); add(2, S(e->block)); add(10, xy(e->p())); add(41, N(e->sx)); add(42, N(e->sy)); add(43, N(e->sx)); add(50, N(e->rotation)); add(70, I(0)); add(71, I(0)); add(44, N(0)); add(45, N(0)); break;
    case EType::AttDef: add(10, xy(e->p())); add(40, N(e->height)); if (!e->attribs.empty()) add(1, S(e->attribs[0].value)), add(2, S(e->attribs[0].tag)); add(3, S(e->block)); add(50, N(e->rotation)); add(7, S(e->style)); add(70, I(0)); break;
    case EType::Hatch: add(10, xy({})); add(2, S(e->pattern)); add(70, I(sameName(e->pattern, "SOLID") ? 1 : 0)); add(71, I(e->sources.empty() ? 0 : 1)); add(91, I(static_cast<long long>(e->loops.size()))); add(52, N(e->patternAngle)); add(41, N(e->patternScale)); break;
    case EType::Dimension:
      add(1, S(e->text)); add(3, S(e->style)); add(42, N(measured(*e)));
      if (e->dim == "Linear" || e->dim == "Aligned") { add(70, I(e->dim == "Linear" ? 0 : 1)); add(10, xy(e->p(2))); add(13, xy(e->p(0))); add(14, xy(e->p(1))); add(50, N(e->rotation)); }
      else { add(70, I(e->dim == "Radius" ? 4 : e->dim == "Diameter" ? 3 : e->dim == "Ordinate" ? 6 : 2)); add(10, xy(e->p(0))); add(15, xy(e->p(1))); }
      break;
    case EType::Leader: for (auto& v : e->v) add(10, xy(v.p)); add(3, S(e->style)); break;
    case EType::Viewport: add(10, xy(e->p())); add(40, N(e->sx)); add(41, N(e->sy)); add(12, xy(e->p(1))); break;
    case EType::Image: add(10, xy(e->p())); add(1, S(e->text)); break;
  }
  return c;
}
Value asList(const Codes& c, std::optional<Value> name) {
  V v;
  if (name) v.push_back(Value::cons(Value::num(-1), *name));
  for (auto& [n, q] : c) v.push_back(Value::cons(Value::num(n), q));
  return Value::list(v);
}
Codes fromList(const Value& v) {
  Codes c;
  for (auto& q : items(v)) if (q.kind == Value::List && q.car().kind == Value::Int) c.push_back({int(q.car().i), q.cdr()});
  return c;
}
const Value* code(const Codes& c, int n) { for (auto& [k, v] : c) if (k == n) return &v; return nullptr; }
P2 pointOf(const Value& v) { return wantPoint(v); }

// The codes put into an object; those that are missing leave it as it is.
void fill(Lisp& l, Entity& e, const Codes& c) {
  auto S = [&](int n, std::string& to) { if (auto* v = code(c, n)) to = wantStr(*v); };
  auto N = [&](int n, double& to) { if (auto* v = code(c, n)) to = wantNumber(*v); };
  auto P = [&](int n, std::size_t at) { if (auto* v = code(c, n)) { if (e.v.size() <= at) e.v.resize(at + 1); e.v[at].p = pointOf(*v); } };
  const auto& t = host(l).s.tables();
  S(8, e.props.layer);
  if (!t.layer(e.props.layer)) { Tables q = t; LayerDef d; d.name = e.props.layer; q.layers.push_back(d); host(l).s.db.setTables(q); }
  S(6, e.props.linetype);
  if (sameName(e.props.linetype, "BYLAYER")) e.props.linetype = "ByLayer"; else if (sameName(e.props.linetype, "BYBLOCK")) e.props.linetype = "ByBlock";
  if (auto* v = code(c, 62)) { e.props.color = int(wantInt(*v)); if (!code(c, 420)) e.props.trueColor.reset(); }
  if (auto* v = code(c, 420)) e.props.trueColor = std::uint32_t(wantInt(*v)) & 0xFFFFFF;
  if (auto* v = code(c, 370)) e.props.lineweight = int(wantInt(*v));
  N(48, e.props.ltscale);
  if (auto* v = code(c, 410)) e.space = sameName(wantStr(*v), "Model") ? "" : wantStr(*v);
  auto words = [&](bool m) {
    auto* v = code(c, 1);
    if (!v) return;
    const std::string s = wantStr(*v), plain = plainText(s, m);
    if (plain == e.text && s == e.raw) return;
    e.raw = m && rawText(plain, true, false) != s ? s : "";
    if (plain != e.text) e.field.clear();
    e.text = plain;
  };
  switch (e.type) {
    case EType::Line: P(10, 0); P(11, 1); break;
    case EType::Ray:
    case EType::XLine: { const P2 way = code(c, 11) ? pointOf(*code(c, 11)) : e.p(1) - e.p(0); P(10, 0); e.v.resize(2); e.v[1].p = e.p(0) + way; break; }
    case EType::Circle: P(10, 0); N(40, e.radius); break;
    case EType::Arc: P(10, 0); N(40, e.radius); N(50, e.a0); N(51, e.a1); while (e.a1 <= e.a0) e.a1 += 2 * kPi; break;
    case EType::Ellipse: P(10, 0); if (auto* v = code(c, 11)) e.major = pointOf(*v); N(40, e.ratio); N(41, e.a0); N(42, e.a1); break;
    case EType::Solid: for (int i = 0; i < 4; ++i) P(10 + i, std::size_t(i)); break;
    case EType::Polyline: {
      if (auto* v = code(c, 70)) e.closed = wantInt(*v) & 1;
      if (!code(c, 10)) break;
      std::vector<Vertex> pts;
      double wide = 0;
      N(43, wide);
      for (auto& [n, v] : c) {
        if (n == 10) pts.push_back({pointOf(v), 0, wide, wide});
        else if (!pts.empty() && n == 40) pts.back().w0 = wantNumber(v);
        else if (!pts.empty() && n == 41) pts.back().w1 = wantNumber(v);
        else if (!pts.empty() && n == 42) pts.back().bulge = wantNumber(v);
      }
      e.v = std::move(pts);
      break;
    }
    case EType::Text: {
      const Entity was = e;
      words(false);
      N(40, e.height); N(50, e.rotation); N(41, e.widthFactor); S(7, e.style);
      const auto *col = code(c, 72), *row = code(c, 73);
      if (col || row) {
        const long long h = col ? wantInt(*col) : 0, v = row ? wantInt(*row) : 0;
        e.attach = h == 4 ? 5 : h == 0 && v == 0 ? 0 : int((v == 3 ? 0 : v == 2 ? 3 : 6) + 1 + std::clamp(h, 0LL, 2LL));
      }
      // 10 is the lower left, 11 the point it hangs on: whichever moved counts.
      const P2 low = code(c, 10) ? pointOf(*code(c, 10)) : e.p(), hang = code(c, 11) ? pointOf(*code(c, 11)) : low;
      if (e.v.empty()) e.v.resize(1);
      if (code(c, 10) || code(c, 11)) e.v[0].p = e.attach ? hang : low;
      break;
    }
    case EType::MText: P(10, 0); words(true); N(40, e.height); N(41, e.boxWidth); N(50, e.rotation); S(7, e.style); if (auto* v = code(c, 71)) e.attach = std::clamp(int(wantInt(*v)), 1, 9); if (auto* v = code(c, 11)) e.rotation = pointOf(*v).angle(); break;
    case EType::Insert: P(10, 0); S(2, e.block); N(41, e.sx); N(42, e.sy); N(50, e.rotation); break;
    case EType::AttDef: P(10, 0); N(40, e.height); N(50, e.rotation); S(7, e.style); S(3, e.block); if (e.attribs.empty()) e.attribs.resize(1); S(1, e.attribs[0].value); S(2, e.attribs[0].tag); e.attribs[0].tag = upper(e.attribs[0].tag); break;
    case EType::Point: P(10, 0); break;
    case EType::Hatch: S(2, e.pattern); N(41, e.patternScale); N(52, e.patternAngle); break;
    case EType::Dimension: S(1, e.text); S(3, e.style); break;
    case EType::Leader: S(3, e.style); break;
    default: break;
  }
}
// Makes sense as an object?
bool sound(const Entity& e, const Tables& t) {
  for (auto& v : e.v) if (!std::isfinite(v.p.x) || !std::isfinite(v.p.y)) return false;
  switch (e.type) {
    case EType::Line: case EType::XLine: case EType::Ray: return e.v.size() == 2;
    case EType::Circle: case EType::Arc: return e.v.size() == 1 && e.radius > 0;
    case EType::Ellipse: return e.v.size() == 1 && e.major.len() > 0 && e.ratio > 0;
    case EType::Polyline: return e.v.size() > 1;
    case EType::Solid: return e.v.size() > 2;
    case EType::Text: case EType::MText: return e.v.size() == 1 && e.height > 0;
    case EType::Insert: return e.v.size() == 1 && t.block(e.block) && e.sx != 0 && e.sy != 0;
    default: return !e.v.empty();
  }
}

// ---- SSGET filters -----------------------------------------------------------------------------------------------------
bool compares(const std::string& op, const Value& is, const Value& want) {
  if (is.kind == Value::List && want.kind == Value::List) {   // points, with one sign for each number: ">,>,*"
    std::vector<std::string> ops{""};
    for (char ch : op) if (ch == ',') ops.emplace_back(); else ops.back() += ch;
    const auto a = items(is), b = items(want);
    for (std::size_t i = 0; i < std::min<std::size_t>(2, b.size()); ++i) if (i < a.size() && !compares(ops.size() > i ? ops[i] : ops.back(), a[i], b[i])) return false;
    return true;
  }
  if (op == "*" ) return true;
  if (is.kind == Value::Str && want.kind == Value::Str) { const bool m = wildcard(upper(is.text()), upper(want.text())); return op == "/=" || op == "!=" || op == "<>" ? !m : m; }
  if (!is.number() || !want.number()) return equal(is, want);
  const double a = is.real(), b = want.real();
  if (op == "&") return (static_cast<long long>(a) & static_cast<long long>(b)) != 0;
  if (op == "&=") return (static_cast<long long>(a) & static_cast<long long>(b)) == static_cast<long long>(b);
  if (op == "<") return a < b;
  if (op == ">") return a > b;
  if (op == "<=") return a <= b + 1e-9;
  if (op == ">=") return a >= b - 1e-9;
  return (std::fabs(a - b) < 1e-9 * (1 + std::fabs(b))) != (op == "/=" || op == "!=" || op == "<>");
}
bool fits(const Codes& has, const Codes& f, std::size_t& i, const std::string& until, char way) {
  bool r = way != '|' && way != '^';
  int ways = 0;
  std::string op = "=";
  while (i < f.size()) {
    const auto& [n, v] = f[i++];
    bool one = false;
    if (n == -4) {
      const std::string w = upper(wantStr(v));
      if (w == until) break;
      if (w == "<AND" || w == "<OR" || w == "<NOT" || w == "<XOR") one = fits(has, f, i, w.substr(1) + ">", w == "<OR" ? '|' : w == "<XOR" ? '^' : w == "<NOT" ? '!' : '&');
      else { op = w; continue; }
    } else for (auto& [k, q] : has) if (k == n && compares(op, q, v)) { one = true; break; }
    op = "=";
    if (way == '|') r |= one; else if (way == '^') ways += one; else r &= one;
  }
  return way == '^' ? ways == 1 : way == '!' ? !r : r;
}

// ---- (command ...) ---------------------------------------------------------------------------------------------------------
void requests(Lisp::Host& h) { for (auto& r : h.inner.requests) h.s.requests.push_back(std::move(r)); h.inner.requests.clear(); }

// The person answers for one question of the command that runs.
void forward(Lisp::Host& h) {
  Wish w;
  w.kind = Wish::Forward;
  w.ask = *h.inner.ask();
  Answer a = h.ask(std::move(w));
  if (h.refusing) return;
  if (a.r.kind == Reply::Point) h.inner.lastPoint = a.r.p;
  h.inner.answer(std::move(a.r));
}
void feed(Lisp& l, const Value& v) {
  auto& h = host(l);
  auto& in = h.inner;
  const Ask* q = in.ask();
  if (v.kind == Value::Str) {
    const std::string& s = v.text();
    if (!q) {
      if (s.empty()) return;
      auto* c = Commands::instance().find(s);
      if (c && l.defined.count(upper(c->name))) throw Error{"a routine cannot start " + c->name + " with (command); call (c:" + lower(c->name) + ") instead"};
      // From a routine LAYER, INSERT and so on ask in the command line and open no window.
      if (c && c->name[0] != '-') if (auto* plain = Commands::instance().find("-" + c->name)) c = plain;
      if (!c) { in.start(s); return; }
      in.start(c->name);
    } else if (s == "\\") {
      const std::string was = q->prompt;
      const bool many = q->selecting;
      do forward(h); while (many && !h.refusing && in.ask() && in.ask()->selecting && in.ask()->prompt == was);
    } else if ((q->want & (WantText | WantPoint | WantNumber | WantAngle | WantPick)) && s.size() > 1 && s[0] == '_' && !in.wantsText()) in.text(s.substr(1));
    else {
      // From a routine TEXT takes one line and is done.
      const bool line = in.command() && in.command()->name == "TEXT" && in.wantsText() && !s.empty();
      in.text(s);
      if (line && in.wantsText()) in.text("");
    }
    return;
  }
  if (!q) {
    if (v.kind == Value::List && v.car().kind == Value::Ent) return;
    throw Error{"invalid command: " + printed(v, true)};
  }
  if (v.number()) in.text(v.kind == Value::Int ? std::to_string(v.i) : exact(v.d));
  else if (v.kind == Value::Ent) in.give({static_cast<Id>(v.i)}, h.pickedAt);
  else if (v.kind == Value::Set) { if (v.ids().empty()) return; in.give(v.ids(), h.pickedAt); }
  else if (v.kind == Value::List && v.car().kind == Value::Ent) { const P2 p = toWorld(l, v.cdr().car()); in.give({static_cast<Id>(v.car().i)}, p); }
  else if (v.kind == Value::List) {
    const P2 p = toWorld(l, v);
    if (q->want & (WantPoint | WantNumber | WantAngle)) in.point(p);
    else if (q->want & WantPick) in.pick(in.pickAt(p, std::max(in.pickRadius, 1e-6)), p);
    else { const P2 u = wantPoint(v); in.text(exact(u.x) + "," + exact(u.y)); }
  } else if (v.kind == Value::Sym && v.sym == l.intern("T")) in.text("");
  else throw Error{"bad argument type in (command): " + printed(v, true)};
}
Value command(Lisp& l, V& a) {
  auto& h = host(l);
  l.flush();
  if (a.empty() || (a.size() == 1 && !a[0])) { if (h.inner.busy()) h.inner.escape(); return {}; }
  // The routine is one step to undo as it is.
  if (!h.inner.busy() && a[0].kind == Value::Str) if (auto* c = Commands::instance().find(a[0].text()); c && (c->name == "UNDO" || c->name == "REDO")) return {};
  for (auto& v : a) { if (l.stop) throw Error{"Function cancelled"}; feed(l, v); requests(h); if (h.refusing) return {}; }
  return {};
}

std::vector<Id> everywhere(Lisp::Host& h) {
  if (!h.mem) return h.s.db.order();
  std::vector<Id> v = h.mem->orderOf("");
  for (auto& t : h.s.tables().layouts) { auto& o = h.mem->orderOf(t.name); v.insert(v.end(), o.begin(), o.end()); }
  return v;
}
Value ssget(Lisp& l, V& a) {
  auto& h = host(l);
  std::string mode;
  std::vector<P2> pts;
  std::optional<Codes> filter;
  for (auto& q : a) {
    if (q.kind == Value::Str) mode = upper(q.text());
    else if (q.kind == Value::List && q.car().number()) pts.push_back(toWorld(l, q));
    else if (q.kind == Value::List && q.car().kind == Value::List && q.car().car().number() && q.car().cdr().kind == Value::List) for (auto& p : items(q)) pts.push_back(toWorld(l, p));
    else if (q.kind == Value::List) filter = fromList(q);
  }
  std::erase(mode, '_');
  std::erase(mode, '.');
  const std::string opts = mode.find(':') == std::string::npos ? "" : mode.substr(mode.find(':'));
  mode = mode.substr(0, mode.find_first_of(":+"));
  std::vector<Id> ids;
  auto order = [&] { return h.s.db.order(); };
  if (mode == "X") ids = everywhere(h);
  else if (mode == "A" || mode == "ALL") { for (Id i : order()) if (h.s.db.editable(i)) ids.push_back(i); }
  else if (mode == "P") ids = h.inner.previous;
  else if (mode == "I") ids.assign(h.s.selection.begin(), h.s.selection.end());
  else if (mode == "L") { for (Id i : order()) if (h.s.db.visible(i)) ids = {ids.empty() ? i : std::max(ids[0], i)}; }
  else if ((mode == "W" || mode == "C") && pts.size() > 1) { const P2 p = pts[0], q = pts[1]; ids = h.inner.pickWindow(h.s.rect(p, q), mode == "C"); }
  else if ((mode == "WP" || mode == "CP") && pts.size() > 2) ids = h.inner.pickWindow(pts, mode == "CP");
  else if (mode == "F" && pts.size() > 1) { for (Id i : order()) if (h.s.db.visible(i) && fenced(*h.s.db.get(i), pts)) ids.push_back(i); }
  else if (mode.empty() && pts.size() == 1) { if (Id i = h.inner.pickAt(pts[0], std::max(h.inner.pickRadius, 1e-6))) ids = {i}; }
  else if (mode.empty()) {
    Wish w;
    w.kind = Wish::Select;
    w.prompt = "Select objects";
    ids = h.ask(w).ids;
    if (h.refusing) return {};
    if (opts.find('S') != std::string::npos && ids.size() > 1) ids.resize(1);
  } else throw Error{"bad SSGET mode string: " + mode};
  if (filter) std::erase_if(ids, [&](Id i) { std::size_t at = 0; return !fits(codes(l, i, 0, true), *filter, at, "", '&'); });
  std::erase_if(ids, [&](Id i) { return !h.s.db.get(i); });
  if (ids.empty()) return {};
  if (mode != "X" && mode != "P") h.inner.previous = ids;
  return Value::set(std::move(ids));
}

Id object(Lisp& l, const Value& v) {
  if (v.kind != Value::Ent) throw Error{"bad argument type: lentityp " + printed(v, true)};
  if (!host(l).s.db.get(static_cast<Id>(v.i))) throw Error{"the object is no longer there"};
  return static_cast<Id>(v.i);
}
Value entmod(Lisp& l, V& a) {
  auto& h = host(l);
  const Codes c = fromList(a[0]);
  auto* n = code(c, -1);
  if (!n) throw Error{"bad DXF group: the object's name (-1) is missing"};
  const Id id = object(l, *n);
  Entity e = *h.s.db.get(id);
  if (n->part) {
    if (std::size_t(n->part) > e.attribs.size()) return a[0];
    auto& t = e.attribs[std::size_t(n->part - 1)];
    if (auto* v = code(c, 1)) { const std::string s = wantStr(*v); if (s != t.value) t.value = s, t.field.clear(); }
    if (auto* v = code(c, 10)) t.pos = pointOf(*v);
    if (auto* v = code(c, 40)) t.height = wantNumber(*v);
    if (auto* v = code(c, 50)) t.rotation = wantNumber(*v);
  } else fill(l, e, c);
  if (!sound(e, h.s.tables())) return {};
  if (!(e == *h.s.db.get(id))) h.s.db.set(id, e);
  return a[0];
}
Value entmake(Lisp& l, V& a) {
  auto& h = host(l);
  const Codes c = fromList(a[0]);
  auto* k = code(c, 0);
  if (!k) return {};
  const std::string kind = upper(wantStr(*k));
  auto put = [&](Entity e) -> Value {
    if (!sound(e, h.s.tables())) return {};
    if (h.block) { h.block->entities.push_back(std::move(e)); return a[0]; }
    h.s.db.add(std::move(e));
    return a[0];
  };
  Entity e;
  e.props = h.s.tables().current;
  e.space = h.mem ? h.mem->space : "";
  e.style = h.s.tables().textStyle;
  if (kind == "BLOCK") { h.block.emplace(); if (auto* n = code(c, 2)) h.block->name = wantStr(*n); if (auto* p = code(c, 10)) h.block->base = pointOf(*p); return a[0]; }
  if (kind == "ENDBLK") {
    if (!h.block || h.block->name.empty()) return {};
    Tables t = h.s.tables();
    for (auto& q : h.block->entities) q.space.clear();
    std::string name = h.block->name;
    if (name[0] == '*') { int n = 1; while (t.block("*U" + std::to_string(n))) ++n; name = h.block->name = "*U" + std::to_string(n); }
    for (auto i = t.blocks.begin(); i != t.blocks.end();) i = sameName(i->first, name) ? t.blocks.erase(i) : std::next(i);
    t.blocks[name] = std::make_shared<const BlockDef>(*h.block);
    h.block.reset();
    h.s.db.setTables(std::move(t));
    return Value::str(name);
  }
  if (kind == "POLYLINE") { h.poly = e; h.poly->type = EType::Polyline; if (auto* f = code(c, 70)) h.poly->closed = wantInt(*f) & 1; if (auto* q = code(c, 8)) h.poly->props.layer = wantStr(*q); if (auto* q = code(c, 62)) h.poly->props.color = int(wantInt(*q)); return a[0]; }
  if (kind == "VERTEX" && h.poly) { Vertex v; if (auto* p = code(c, 10)) v.p = pointOf(*p); if (auto* q = code(c, 40)) v.w0 = wantNumber(*q); if (auto* q = code(c, 41)) v.w1 = wantNumber(*q); if (auto* q = code(c, 42)) v.bulge = wantNumber(*q); h.poly->v.push_back(v); return a[0]; }
  if (kind == "SEQEND") { if (!h.poly) return a[0]; Entity q = std::move(*h.poly); h.poly.reset(); fill(l, q, {}); return put(std::move(q)); }
  if (kind == "LAYER") {
    auto* n = code(c, 2);
    if (!n || h.s.tables().layer(wantStr(*n))) return {};
    LayerDef d;
    d.name = wantStr(*n);
    if (auto* v = code(c, 62)) d.color = int(std::llabs(wantInt(*v))), d.on = wantInt(*v) >= 0;
    if (auto* v = code(c, 6); v && h.s.tables().linetype(wantStr(*v))) d.linetype = wantStr(*v);
    if (auto* v = code(c, 370)) d.lineweight = int(wantInt(*v));
    if (auto* v = code(c, 70)) d.frozen = wantInt(*v) & 1, d.locked = (wantInt(*v) & 4) != 0;
    Tables t = h.s.tables();
    t.layers.push_back(d);
    h.s.db.setTables(std::move(t));
    return a[0];
  }
  if (kind == "ATTRIB") {                                  // belongs to the insert made before it
    const auto& o = h.s.db.order();
    if (o.empty() || h.s.db.get(o.back())->type != EType::Insert) return {};
    Entity q = *h.s.db.get(o.back());
    Attrib t;
    t.height = h.s.tables().textHeight;
    if (auto* v = code(c, 2)) t.tag = upper(wantStr(*v));
    if (auto* v = code(c, 1)) t.value = wantStr(*v);
    if (auto* v = code(c, 10)) t.pos = pointOf(*v);
    if (auto* v = code(c, 40)) t.height = wantNumber(*v);
    if (auto* v = code(c, 50)) t.rotation = wantNumber(*v);
    q.attribs.push_back(t);
    h.s.db.set(o.back(), q);
    return a[0];
  }
  auto type = typeFromName(kind);
  if (!type || *type == EType::Hatch || *type == EType::Dimension || *type == EType::Viewport || *type == EType::Image || *type == EType::Leader) return {};
  e.type = *type;
  if (e.type == EType::Text) e.attach = 0;
  fill(l, e, c);
  return put(std::move(e));
}
Value next(Lisp& l, V& a) {
  auto& h = host(l);
  if (a.empty() || !a[0]) { auto& o = h.s.db.order(); return o.empty() ? Value() : Value::ent(o.front()); }
  const Id id = object(l, a[0]);
  const Entity& e = *h.s.db.get(id);
  if (e.type == EType::Insert && !e.attribs.empty() && a[0].part <= int(e.attribs.size())) return Value::ent(id, a[0].part + 1);
  const auto& o = h.mem ? h.mem->orderOf(e.space) : h.s.db.order();
  auto i = std::find(o.begin(), o.end(), id);
  return i == o.end() || ++i == o.end() ? Value() : Value::ent(*i);
}

// ---- tables and settings -----------------------------------------------------------------------------------------------------
std::vector<Codes> records(Lisp& l, const std::string& kind) {
  const auto& t = host(l).s.tables();
  std::vector<Codes> v;
  auto S = [](const std::string& s) { return Value::str(s); };
  auto one = [&](const std::string& name, long long flags) -> Codes& { v.push_back({{0, S(kind)}, {2, S(name)}, {70, Value::num(flags)}}); return v.back(); };
  if (kind == "LAYER") for (auto& q : t.layers) { auto& c = one(q.name, (q.frozen ? 1 : 0) | (q.locked ? 4 : 0)); c.push_back({62, Value::num(q.on ? q.color : -q.color)}); c.push_back({6, S(q.linetype)}); c.push_back({290, Value::num(q.plot)}); c.push_back({370, Value::num(q.lineweight)}); }
  else if (kind == "BLOCK") for (auto& [n, b] : t.blocks) { const bool att = std::any_of(b->entities.begin(), b->entities.end(), [](auto& e) { return e.type == EType::AttDef; }); auto& c = one(b->name, (att ? 2 : 0) | (b->path.empty() ? 0 : 4)); c.push_back({10, xy(b->base)}); if (!b->path.empty()) c.push_back({1, S(b->path)}); }
  else if (kind == "STYLE") for (auto& q : t.textStyles) { auto& c = one(q.name, 0); c.push_back({40, Value::real(q.height)}); c.push_back({41, Value::real(q.widthFactor)}); c.push_back({50, Value::real(q.oblique)}); c.push_back({3, S(q.font)}); }
  else if (kind == "LTYPE") for (auto& q : t.linetypes) one(q.name, 0).push_back({3, S(q.description)});
  else if (kind == "DIMSTYLE") for (auto& q : t.dimStyles) { auto& c = one(q.name, 0); c.push_back({40, Value::real(q.scale)}); c.push_back({140, Value::real(q.text)}); }
  else if (kind == "UCS") for (auto& q : t.ucss) { auto& c = one(q.name, 0); c.push_back({10, xy(q.origin)}); c.push_back({11, xy(draft::polar({}, q.angle, 1))}); }
  else if (kind == "VIEW") for (auto& q : t.views) { auto& c = one(q.name, 0); c.push_back({40, Value::real(q.height)}); c.push_back({41, Value::real(q.width)}); c.push_back({10, xy(q.center)}); }
  else if (kind != "APPID" && kind != "VPORT") throw Error{"bad argument value: table " + kind};
  return v;
}
Value setting(Lisp& l, const std::string& name) {
  auto& h = host(l);
  const std::string n = upper(name);
  const auto& t = h.s.tables();
  const std::filesystem::path file = u8(h.mem ? h.mem->file : "");
  auto S = [](const std::string& s) { return Value::str(s); };
  if (n == "DWGNAME") return S(str(file.filename()));
  if (n == "DWGPREFIX") { const std::string p = str(file.parent_path()); return S(p.empty() ? p : p + (p.find('\\') != std::string::npos ? "\\" : "/")); }
  if (n == "DWGTITLED") return Value::num(file.has_parent_path());
  if (n == "CTAB") return S(h.mem && !h.mem->space.empty() ? h.mem->space : "Model");
  if (n == "TILEMODE") return Value::num(!h.mem || h.mem->space.empty());
  if (n == "CVPORT") return Value::num(!h.mem || h.mem->space.empty() ? 2 : 1);
  if (n == "ACADVER") return S("24.0");
  if (n == "PRODUCT" || n == "PROGRAM") return S(AK_APP_NAME);
  if (n == "LASTPOINT") return Value::point(t.ucs.local(h.inner.lastPoint.value_or(P2{})));
  if (n == "CDATE" || n == "DATE") {
    const std::time_t now = std::time(nullptr);
    std::tm q{};
#if defined(_WIN32)
    localtime_s(&q, &now);
#else
    localtime_r(&now, &q);
#endif
    if (n == "CDATE") return Value::real((q.tm_year + 1900) * 1e4 + (q.tm_mon + 1) * 1e2 + q.tm_mday + (q.tm_hour * 1e4 + q.tm_min * 1e2 + q.tm_sec) / 1e6);
    const int a = (14 - q.tm_mon - 1) / 12, y = q.tm_year + 1900 + 4800 - a, m = q.tm_mon + 1 + 12 * a - 3;
    return Value::real(q.tm_mday + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045 + (q.tm_hour * 3600 + q.tm_min * 60 + q.tm_sec) / 86400.0);
  }
  if (n == "MILLISECS") return Value::num(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() & 0x3FFFFFFF);
  if (n == "INSUNITS") return Value::num(t.insunits == "Inches" ? 1 : t.insunits == "Feet" ? 2 : t.insunits == "Millimeters" ? 4 : t.insunits == "Centimeters" ? 5 : t.insunits == "Meters" ? 6 : 0);
  if (n == "EXTMIN" || n == "EXTMAX") { Box2 b; for (Id i : h.s.db.order()) if (auto k = h.s.db.get(i)->type; k != EType::XLine && k != EType::Ray) b.add(h.s.db.box(i)); return Value::point(!b.valid() ? P2{} : n == "EXTMIN" ? b.lo : b.hi); }
  if (n == "LIMMIN") return Value::point(t.limLo);
  if (n == "LIMMAX") return Value::point(t.limHi);
  if (n == "UCSORG") return Value::point(t.ucs.origin);
  if (auto* v = variable(name)) {
    const std::string s = v->get(h.inner);
    char* e = nullptr;
    const double d = std::strtod(s.c_str(), &e);
    if (s.empty() || *e || n == "CECOLOR") return S(s);
    static const char* const whole[] = {"AUNITS", "AUPREC", "LUNITS", "LUPREC", "PDMODE", "MEASUREMENT", "TRIMMODE", "EDGEMODE", "HPASSOC", "POLYSIDES"};
    if (std::any_of(std::begin(whole), std::end(whole), [&](auto* k) { return n == k; })) return Value::num(static_cast<long long>(d));
    return Value::real(n == "HPANG" ? d * kPi / 180 : d);
  }
  if (auto i = h.vars().find(n); i != h.vars().end()) return i->second;
  // What programs usually answer for settings that change nothing here.
  static const std::map<std::string, int> usual{{"CMDECHO", 1}, {"OSMODE", 0}, {"ORTHOMODE", 0}, {"SNAPMODE", 0}, {"GRIDMODE", 0}, {"BLIPMODE", 0}, {"HIGHLIGHT", 1}, {"REGENMODE", 1}, {"ATTREQ", 1}, {"ATTDIA", 0}, {"ATTMODE", 1}, {"FILEDIA", 1}, {"CMDDIA", 1}, {"EXPERT", 0}, {"NOMUTT", 0}, {"PICKFIRST", 1}, {"PICKSTYLE", 1}, {"PICKADD", 1}, {"PICKAUTO", 1}, {"DIMZIN", 8}, {"DRAGMODE", 2}, {"MIRRTEXT", 0}, {"QAFLAGS", 0}, {"ERRNO", 0}, {"AUTOSNAP", 63}, {"PLINETYPE", 2}, {"DELOBJ", 1}, {"UCSICON", 3}, {"WORLDUCS", 1}, {"CMDACTIVE", 0}, {"PEDITACCEPT", 0}, {"MENUECHO", 0}, {"XLOADCTL", 1}, {"ELEVATION", 0}, {"THICKNESS", 0}, {"ANGDIR", 0}, {"ANGBASE", 0}, {"UNITMODE", 0}, {"SPLFRAME", 0}, {"TEXTFILL", 1}, {"FILLMODE", 1}, {"LTSCALE", 1}, {"PSLTSCALE", 1}, {"USERI1", 0}, {"USERI2", 0}, {"USERI3", 0}, {"USERI4", 0}, {"USERI5", 0}};
  if (auto i = usual.find(n); i != usual.end()) return Value::num(i->second);
  if (n.size() == 6 && n.rfind("USERR", 0) == 0) return Value::real(0);
  if (n.size() == 6 && n.rfind("USERS", 0) == 0) return S("");
  return {};
}
Value setSetting(Lisp& l, const std::string& name, const Value& v) {
  auto& h = host(l);
  const std::string n = upper(name);
  const std::string s = v.kind == Value::Str ? v.text() : v.kind == Value::Int ? std::to_string(v.i) : v.kind == Value::Real ? exact(n == "HPANG" ? v.d * 180 / kPi : v.d) : "";
  if (n == "LASTPOINT") h.inner.lastPoint = toWorld(l, v);
  else if (n == "CTAB") {
    if (!h.mem) return {};
    if (sameName(s, "Model")) h.mem->space.clear();
    else { bool there = false; for (auto& q : h.s.tables().layouts) if (sameName(q.name, s)) h.mem->space = q.name, there = true; if (!there) throw Error{"AutoCAD variable setting rejected: CTAB"}; }
    h.s.ui({"space", h.mem->space, {}});
  }
  else if (auto* k = variable(name)) { if (!k->set(h.inner, s)) throw Error{"AutoCAD variable setting rejected: " + n + " " + printed(v, true)}; }
  else if (setting(l, name)) h.vars()[n] = v;
  else throw Error{"AutoCAD variable setting rejected: " + n};
  return v;
}

// ---- files -------------------------------------------------------------------------------------------------------------------
std::filesystem::path place(Lisp& l, std::string f) {
#if !defined(_WIN32)
  std::replace(f.begin(), f.end(), '\\', '/');
#endif
  const auto p = u8(f);
  if (p.is_absolute() || !l.host || !l.host->mem) return p;
  const auto dir = u8(l.host->mem->file).parent_path();
  return dir.empty() ? p : dir / p;
}
std::string search(Lisp& l, const std::string& f, bool lsp) {
  std::error_code ec;
  std::vector<std::filesystem::path> all{place(l, f)};
  if (!l.folder.empty() && !u8(f).is_absolute()) all.push_back(u8(l.folder) / u8(f));
  for (auto& p : all) for (const char* e : {"", ".lsp"}) {
    if (*e && (!lsp || p.has_extension())) continue;
    auto q = p;
    q += e;
    if (std::filesystem::is_regular_file(q, ec)) return str(q);
  }
  return "";
}
Value say(Lisp& l, V& a, bool quoted, bool lineFirst) {
  if (a.empty()) return Value::symbol(l.intern(""));
  std::string s = printed(a[0], quoted);
  if (lineFirst) s = "\n" + s + " ";
  if (a.size() > 1 && a[1].kind == Value::File) static_cast<Stream*>(a[1].p.get())->f << s;
  else l.print(s);
  return a[0];
}
std::fstream& stream(const Value& v) { if (v.kind != Value::File) throw Error{"bad argument type: streamp " + printed(v, true)}; return static_cast<Stream*>(v.p.get())->f; }

// ---- curves and properties ------------------------------------------------------------------------------------------------------
const Entity& curve(Lisp& l, const Value& v) { const Entity& e = *host(l).s.db.get(object(l, v)); if (!e.isCurve()) throw Error{"this object is not a curve"}; return e; }
template <int N> struct Name { char s[N]; constexpr Name(const char (&q)[N]) { for (int i = 0; i < N; ++i) s[i] = q[i]; } };
Value get(Lisp& l, const Value& v, const std::string& what) {
  const std::string n = upper(what);
  if (v.kind != Value::Ent) {
    if (n == "ACTIVEDOCUMENT" || n == "MODELSPACE" || n == "ACTIVELAYOUT") return l.True();
    if (n == "NAME" || n == "FULLNAME") return n == "NAME" ? setting(l, "DWGNAME") : Value::str(host(l).mem ? host(l).mem->file : "");
    throw Error{AK_APP_NAME " does not have the property " + n};
  }
  const Entity& e = *host(l).s.db.get(object(l, v));
  if (v.part) {
    if (std::size_t(v.part) > e.attribs.size()) return {};
    auto& a = e.attribs[std::size_t(v.part - 1)];
    if (n == "TAGSTRING") return Value::str(a.tag);
    if (n == "TEXTSTRING") return Value::str(a.value);
  }
  if (n == "LAYER") return Value::str(e.props.layer);
  if (n == "COLOR") return Value::num(e.props.color);
  if (n == "LINETYPE") return Value::str(e.props.linetype);
  if (n == "LINETYPESCALE") return Value::real(e.props.ltscale);
  if (n == "LINEWEIGHT") return Value::num(e.props.lineweight);
  if (n == "HANDLE") return Value::str(e.handle);
  if (n == "OBJECTNAME") {
    static const std::map<EType, const char*> names{{EType::Line, "AcDbLine"}, {EType::Polyline, "AcDbPolyline"}, {EType::Circle, "AcDbCircle"}, {EType::Arc, "AcDbArc"}, {EType::Ellipse, "AcDbEllipse"}, {EType::Spline, "AcDbSpline"}, {EType::Text, "AcDbText"}, {EType::MText, "AcDbMText"}, {EType::Insert, "AcDbBlockReference"}, {EType::Hatch, "AcDbHatch"}, {EType::Point, "AcDbPoint"}, {EType::Leader, "AcDbLeader"}, {EType::Solid, "AcDbTrace"}, {EType::XLine, "AcDbXline"}, {EType::Ray, "AcDbRay"}, {EType::Viewport, "AcDbViewport"}, {EType::Wipeout, "AcDbWipeout"}, {EType::Image, "AcDbRasterImage"}, {EType::AttDef, "AcDbAttributeDefinition"}};
    auto i = names.find(e.type);
    return Value::str(i != names.end() ? i->second : e.dim == "Aligned" ? "AcDbAlignedDimension" : e.dim == "Linear" ? "AcDbRotatedDimension" : "AcDbDimension");
  }
  if (n == "AREA") return Value::real(area(e));
  if (n == "LENGTH" || n == "ARCLENGTH" || n == "CIRCUMFERENCE" || n == "PERIMETER") return Value::real(length(e));
  if (n == "RADIUS") return Value::real(e.radius);
  if (n == "DIAMETER") return Value::real(e.radius * 2);
  if (n == "CLOSED") return Value::num(isClosed(e) ? -1 : 0);
  if (n == "HEIGHT") return Value::real(e.height);
  if (n == "ROTATION") return Value::real(e.rotation);
  if (n == "TEXTSTRING") return Value::str(e.text);
  if (n == "STYLENAME") return Value::str(e.style);
  if (n == "NAME" || n == "EFFECTIVENAME") return Value::str(e.block);
  if (n == "HASATTRIBUTES") return Value::num(e.attribs.empty() ? 0 : -1);
  if (n == "XSCALEFACTOR") return Value::real(e.sx);
  if (n == "YSCALEFACTOR") return Value::real(e.sy);
  if (n == "PATTERNNAME") return Value::str(e.pattern);
  if (n == "MEASUREMENT") return Value::real(measured(e));
  if (n == "TEXTOVERRIDE") return Value::str(e.text);
  if (n == "STARTPOINT" || n == "ENDPOINT") { const auto r = range(e); return Value::point(pointAt(e, n[0] == 'S' ? r.lo : r.hi)); }
  if (n == "CENTER" || n == "INSERTIONPOINT") return Value::point(e.p());
  if (n == "STARTANGLE") return Value::real(e.a0);
  if (n == "ENDANGLE") return Value::real(e.a1);
  throw Error{AK_APP_NAME " does not have the property " + n};
}
Value putProperty(Lisp& l, const Value& v, const std::string& what, const Value& to) {
  const std::string n = upper(what);
  const Id id = object(l, v);
  Entity e = *host(l).s.db.get(id);
  if (v.part) {
    if (std::size_t(v.part) > e.attribs.size() || n != "TEXTSTRING") return {};
    e.attribs[std::size_t(v.part - 1)].value = wantStr(to);
  }
  else if (n == "LAYER") fill(l, e, {{8, to}});
  else if (n == "COLOR") fill(l, e, {{62, to}});
  else if (n == "LINETYPE") fill(l, e, {{6, to}});
  else if (n == "LINETYPESCALE") fill(l, e, {{48, to}});
  else if (n == "LINEWEIGHT") fill(l, e, {{370, to}});
  else if (n == "TEXTSTRING" || n == "TEXTOVERRIDE") fill(l, e, {{1, to}});
  else if (n == "HEIGHT") e.height = wantNumber(to);
  else if (n == "ROTATION") e.rotation = wantNumber(to);
  else if (n == "RADIUS") e.radius = wantNumber(to);
  else if (n == "DIAMETER") e.radius = wantNumber(to) / 2;
  else if (n == "CLOSED") e.closed = to.kind == Value::Int ? to.i != 0 : bool(to);
  else if (n == "STYLENAME") e.style = wantStr(to);
  else if (n == "XSCALEFACTOR") e.sx = wantNumber(to);
  else if (n == "YSCALEFACTOR") e.sy = wantNumber(to);
  else if (n == "CONSTANTWIDTH") { for (auto& q : e.v) q.w0 = q.w1 = wantNumber(to); }
  else if ((n == "STARTPOINT" || n == "ENDPOINT") && e.type == EType::Line) e.v[n[0] == 'S' ? 0 : 1].p = pointOf(to);
  else if ((n == "CENTER" || n == "INSERTIONPOINT") && !e.v.empty()) e.v[0].p = pointOf(to);
  else throw Error{AK_APP_NAME " cannot change the property " + n};
  if (sound(e, host(l).s.tables())) host(l).s.db.set(id, e);
  return {};
}
template <Name P> Value getter(Lisp& l, V& a) { return get(l, a[0], P.s); }
template <Name P> Value putter(Lisp& l, V& a) { return putProperty(l, a[0], P.s, a[1]); }
template <Name P> void property(Lisp& l) {
  static const std::string g = std::string("VLA-GET-") + P.s, p = std::string("VLA-PUT-") + P.s;
  l.def(g.c_str(), getter<P>, 1, 1);
  l.def(p.c_str(), putter<P>, 2, 2);
}
Value nothing(Lisp&, V&) { return {}; }
Value first(Lisp&, V& a) { return a[0]; }
}  // namespace

void Lisp::flush() {
  if (!host) { line.clear(); return; }
  if (!line.empty()) host->s.print(line);
  line.clear();
}

void registerDrawing(Lisp& L) {
  auto def = [&](const char* n, Builtin f, int least, int most = -1) { L.def(n, f, least, most); };
  // questions
  def("INITGET", [](Lisp& l, V& a) {
    auto& h = host(l);
    h.bits = 0;
    h.keys.clear();
    for (auto& q : a) {
      if (q.kind == Value::Int) h.bits = int(q.i);
      else if (q.kind == Value::Str) { std::istringstream w(q.text()); for (std::string k; w >> k && k[0] != '_';) { if (auto c = k.find(','); c != std::string::npos) k = k.substr(0, c); h.keys.push_back(k); } }
    }
    return Value();
  }, 0, 2);
  def("GETPOINT", [](Lisp& l, V& a) { return answered(l, Wish::Point, given(l, a), "Specify point", [&](const Reply& r) { host(l).inner.lastPoint = r.p; return fromWorld(l, r.p); }); }, 0, 2);
  def("GETCORNER", [](Lisp& l, V& a) { return answered(l, Wish::Corner, given(l, a), "Specify other corner", [&](const Reply& r) { return fromWorld(l, r.p); }); }, 1, 2);
  def("GETDIST", [](Lisp& l, V& a) { return answered(l, Wish::Dist, given(l, a), "Specify distance", [](const Reply& r) { return Value::real(r.n); }); }, 0, 2);
  auto angle = [](Lisp& l, V& a) { return answered(l, Wish::Angle, given(l, a), "Specify angle", [&](const Reply& r) { return Value::real(norm2pi(r.clicked ? r.n - host(l).s.tables().ucs.angle : r.n)); }); };
  def("GETANGLE", angle, 0, 2);
  def("GETORIENT", angle, 0, 2);
  def("GETREAL", [](Lisp& l, V& a) { return answered(l, Wish::Number, given(l, a), "Enter a number", [](const Reply& r) { return Value::real(r.n); }); }, 0, 1);
  def("GETINT", [](Lisp& l, V& a) { return answered(l, Wish::Number, given(l, a), "Enter a whole number", [&](const Reply& r) { if (r.n != std::floor(r.n) || std::fabs(r.n) > 2e9) { host(l).s.print("Requires a whole number."); return Value(); } return Value::num(static_cast<long long>(r.n)); }); }, 0, 1);
  def("GETSTRING", [](Lisp& l, V& a) {
    auto& h = host(l);
    h.keys.clear();
    h.bits = 0;
    Wish w = question(h, Wish::Text, !a.empty() && a.back().kind == Value::Str ? a.back().text() : "Enter text");
    const Answer q = h.ask(w);
    return h.refusing ? Value() : Value::str(q.r.kind == Reply::Text || q.r.kind == Reply::Key ? q.r.s : "");
  }, 0, 2);
  def("GETKWORD", [](Lisp& l, V& a) { if (host(l).keys.empty()) return Value(); return answered(l, Wish::Key, given(l, a), "Enter an option", [](const Reply&) { return Value(); }); }, 0, 1);
  auto entsel = [](Lisp& l, V& a) {
    auto& h = host(l);
    h.bits = 0;
    Wish w = question(h, Wish::Entity, !a.empty() && a[0].kind == Value::Str ? a[0].text() : "Select object");
    h.keys.clear();
    const Answer q = h.ask(w);
    if (h.refusing) return Value();
    if (q.r.kind == Reply::Key) return Value::str(q.r.s);
    if (q.r.kind != Reply::Pick || !q.r.id) { h.vars()["ERRNO"] = Value::num(q.r.kind == Reply::Enter ? 52 : 7); return Value(); }
    h.pickedAt = q.r.p;
    return Value::list({Value::ent(q.r.id), fromWorld(l, q.r.p)});
  };
  def("ENTSEL", entsel, 0, 1);
  static const Builtin sel = entsel;
  def("NENTSEL", [](Lisp& l, V& a) {                       // the value of a block under the cursor, or the object
    Value v = sel(l, a);
    if (v.kind != Value::List) return v;
    const Id id = static_cast<Id>(v.car().i);
    const Entity& e = *host(l).s.db.get(id);
    const P2 p = host(l).pickedAt;
    for (std::size_t i = 0; i < e.attribs.size(); ++i) {
      Entity t = makeText(e.attribs[i].pos, e.attribs[i].value, e.attribs[i].height, e.attribs[i].rotation);
      if (boundsIn(t, host(l).s.tables()).grown(host(l).inner.pickRadius).contains(p)) return Value::list({Value::ent(id, int(i) + 1), v.cdr().car()});
    }
    return v;
  }, 0, 1);

  // commands
  def("COMMAND", command, 0);
  def("COMMAND-S", command, 0);
  def("VL-CMDF", [](Lisp& l, V& a) { command(l, a); return l.True(); }, 0);

  // selection sets
  def("SSGET", ssget, 0, 4);
  def("SSADD", [](Lisp& l, V& a) {
    Value s = a.size() > 1 && a[1] ? a[1] : Value::set({});
    if (s.kind != Value::Set) throw Error{"bad argument type: lselsetp " + printed(s, true)};
    if (!a.empty() && a[0]) { const Id i = object(l, a[0]); auto& v = s.ids(); if (std::find(v.begin(), v.end(), i) == v.end()) v.push_back(i); }
    return s;
  }, 0, 2);
  def("SSDEL", [](Lisp&, V& a) { if (a[1].kind != Value::Set) throw Error{"bad argument type: lselsetp"}; return std::erase(a[1].ids(), static_cast<Id>(a[0].i)) ? a[1] : Value(); }, 2, 2);
  def("SSLENGTH", [](Lisp&, V& a) { if (a[0].kind != Value::Set) throw Error{"bad argument type: lselsetp " + printed(a[0], true)}; return Value::num(static_cast<long long>(a[0].ids().size())); }, 1, 1);
  def("SSNAME", [](Lisp&, V& a) { if (a[0].kind != Value::Set) throw Error{"bad argument type: lselsetp " + printed(a[0], true)}; const double i = wantNumber(a[1]); return i < 0 || i >= double(a[0].ids().size()) ? Value() : Value::ent(a[0].ids()[std::size_t(i)]); }, 2, 2);
  def("SSMEMB", [](Lisp&, V& a) { if (a[1].kind != Value::Set) throw Error{"bad argument type: lselsetp"}; auto& v = a[1].ids(); return std::find(v.begin(), v.end(), static_cast<Id>(a[0].i)) == v.end() ? Value() : a[0]; }, 2, 2);
  def("SSSETFIRST", [](Lisp& l, V& a) { auto& s = host(l).s.selection; s.clear(); if (a.size() > 1 && a[1].kind == Value::Set) s.insert(a[1].ids().begin(), a[1].ids().end()); host(l).s.str["lispkeep"] = "1"; return Value::list(a); }, 1, 2);

  // objects
  def("ENTLAST", [](Lisp& l, V&) { Id last = 0; for (Id i : host(l).s.db.order()) last = std::max(last, i); return last ? Value::ent(last) : Value(); }, 0, 0);
  def("ENTNEXT", next, 0, 1);
  def("ENTGET", [](Lisp& l, V& a) { if (a[0].kind != Value::Ent) object(l, a[0]); if (!host(l).s.db.get(static_cast<Id>(a[0].i))) return Value(); return asList(codes(l, static_cast<Id>(a[0].i), a[0].part, false), a[0]); }, 1, 2);
  def("ENTMOD", entmod, 1, 1);
  def("ENTMAKE", entmake, 0, 1);
  def("ENTMAKEX", [](Lisp& l, V& a) { const auto had = host(l).s.db.order().size(); const Value r = entmake(l, a); auto& o = host(l).s.db.order(); return r && o.size() > had ? Value::ent(o.back()) : r; }, 1, 1);
  def("ENTDEL", [](Lisp& l, V& a) { host(l).s.db.erase(object(l, a[0])); return a[0]; }, 1, 1);
  def("ENTUPD", first, 1, 1);
  def("HANDENT", [](Lisp& l, V& a) { for (Id i : everywhere(host(l))) if (sameName(host(l).s.db.get(i)->handle, wantStr(a[0]))) return Value::ent(i); return Value(); }, 1, 1);
  def("TBLSEARCH", [](Lisp& l, V& a) { for (auto& c : records(l, upper(wantStr(a[0])))) if (sameName(code(c, 2)->text(), wantStr(a[1]))) return asList(c, {}); return Value(); }, 2, 3);
  def("TBLNEXT", [](Lisp& l, V& a) { const std::string k = upper(wantStr(a[0])); auto& i = host(l).at[k]; if (a.size() > 1 && a[1]) i = 0; const auto r = records(l, k); return i < r.size() ? asList(r[i++], {}) : Value(); }, 1, 2);
  def("GETVAR", [](Lisp& l, V& a) { return setting(l, a[0].kind == Value::Sym ? a[0].sym->name : wantStr(a[0])); }, 1, 1);
  def("SETVAR", [](Lisp& l, V& a) { return setSetting(l, a[0].kind == Value::Sym ? a[0].sym->name : wantStr(a[0]), a[1]); }, 2, 2);
  def("OSNAP", [](Lisp& l, V& a) {
    auto& h = host(l);
    static const std::map<std::string, unsigned> words{{"END", SnapEnd}, {"MID", SnapMid}, {"CEN", SnapCenter}, {"NOD", SnapNode}, {"QUA", SnapQuadrant}, {"INS", SnapInsertion}, {"NEA", SnapNearest}};
    unsigned mask = 0;
    std::string w;
    for (char c : upper(wantStr(a[1])) + ",") if (c == ',') { if (auto i = words.find(w.substr(0, 3)); i != words.end()) mask |= i->second; w.clear(); } else if (c != '_') w += c;
    const P2 p = toWorld(l, a[0]);
    const double r = std::max(h.inner.pickRadius * 2, 1e-6);
    std::vector<SnapPoint> found;
    Box2 b;
    b.add(p);
    for (Id i : h.s.db.inBox(b.grown(r))) { staticSnaps(*h.s.db.get(i), mask, found); if (mask & SnapNearest) relativeSnaps(*h.s.db.get(i), SnapNearest, p, {}, found); }
    const SnapPoint* best = nullptr;
    for (auto& q : found) if (dist(q.p, p) <= r && (!best || dist(q.p, p) < dist(best->p, p))) best = &q;
    return best ? fromWorld(l, best->p) : Value();
  }, 2, 2);
  def("TRANS", [](Lisp& l, V& a) {
    const auto& u = host(l).s.tables().ucs;
    auto ucs = [](const Value& v) { return v.kind == Value::Int && v.i == 1; };
    const P2 p = wantPoint(a[0]);
    if (ucs(a[1]) == ucs(a[2])) return a[0];
    const bool way = a.size() > 3 && a[3];
    const P2 q = ucs(a[1]) ? u.world(p) : u.local(p), o = ucs(a[1]) ? u.world({}) : u.local({});
    return Value::point(way ? q - o : q);
  }, 3, 4);
  def("TEXTBOX", [](Lisp& l, V& a) {
    Entity e = makeText({}, "", host(l).s.tables().textHeight);
    e.style = host(l).s.tables().textStyle;
    Codes c = fromList(a[0]);
    std::erase_if(c, [](auto& q) { return q.first == 10 || q.first == 11 || q.first == 50 || q.first == 72 || q.first == 73; });
    fill(l, e, c);
    const auto q = layoutText(e, host(l).s.tables());
    return Value::list({Value::point(q.box.lo), Value::point(q.box.hi)});
  }, 1, 1);
  def("REDRAW", nothing, 0);
  def("GRDRAW", nothing, 0);
  def("GRTEXT", nothing, 0);
  def("GRAPHSCR", nothing, 0);
  def("TEXTSCR", nothing, 0);
  def("TEXTPAGE", nothing, 0);
  def("SETFUNHELP", nothing, 0);
  def("REGAPP", nothing, 0);
  def("GC", nothing, 0);
  def("VER", [](Lisp&, V&) { return Value::str("AutoLISP in " AK_APP_NAME " (en)"); }, 0, 0);
  def("GETENV", [](Lisp&, V&) { return Value(); }, 1, 1);

  // showing and formatting
  def("PRINC", [](Lisp& l, V& a) { return say(l, a, false, false); }, 0, 2);
  def("PRIN1", [](Lisp& l, V& a) { return say(l, a, true, false); }, 0, 2);
  def("PRINT", [](Lisp& l, V& a) { return say(l, a, true, true); }, 0, 2);
  def("PROMPT", [](Lisp& l, V& a) { l.print(wantStr(a[0])); return Value(); }, 1, 1);
  def("TERPRI", [](Lisp& l, V&) { l.print("\n"); return Value(); }, 0, 0);
  def("ALERT", [](Lisp& l, V& a) { l.flush(); host(l).s.ui({"message", wantStr(a[0]), {}}); l.print(wantStr(a[0]) + "\n"); return Value(); }, 1, 1);
  def("RTOS", [](Lisp& l, V& a) {
    const auto& t = host(l).s.tables();
    const Value zin = setting(l, "DIMZIN");
    return Value::str(formatLength(wantNumber(a[0]), a.size() > 1 && a[1] ? std::clamp(int(wantInt(a[1])), 1, 5) : t.lunits, a.size() > 2 && a[2] ? int(wantInt(a[2])) : t.luprec, zin.kind == Value::Int && !(zin.i & 8)));
  }, 1, 3);
  def("ANGTOS", [](Lisp& l, V& a) { const auto& t = host(l).s.tables(); std::string s = formatAngle(norm2pi(wantNumber(a[0])), a.size() > 1 && a[1] ? std::clamp(int(wantInt(a[1])), 0, 4) : t.aunits, a.size() > 2 && a[2] ? int(wantInt(a[2])) : t.auprec); if (auto d = s.find("\xC2\xB0"); d != std::string::npos && d + 2 == s.size()) s.erase(d); return Value::str(s); }, 1, 3);
  def("DISTOF", [](Lisp&, V& a) { auto d = parseLength(wantStr(a[0])); return d ? Value::real(*d) : Value(); }, 1, 2);
  def("ANGTOF", [](Lisp&, V& a) { auto d = parseAngle(wantStr(a[0])); return d ? Value::real(*d) : Value(); }, 1, 2);
  def("CVUNIT", [](Lisp&, V& a) {
    static const std::map<std::string, double> mm{{"MM", 1}, {"MILLIMETER", 1}, {"MILLIMETERS", 1}, {"CM", 10}, {"CENTIMETER", 10}, {"CENTIMETERS", 10}, {"M", 1000}, {"METER", 1000}, {"METERS", 1000}, {"INCH", 25.4}, {"INCHES", 25.4}, {"IN", 25.4}, {"FEET", 304.8}, {"FOOT", 304.8}, {"FT", 304.8}, {"YARD", 914.4}, {"YARDS", 914.4}};
    auto f = mm.find(upper(wantStr(a[1]))), t = mm.find(upper(wantStr(a[2])));
    return f == mm.end() || t == mm.end() ? Value() : Value::real(wantNumber(a[0]) * f->second / t->second);
  }, 3, 3);

  // files
  def("LOAD", [](Lisp& l, V& a) {
    const std::string f = search(l, wantStr(a[0]), true);
    if (f.empty()) { if (a.size() > 1) return a[1]; throw Error{"LOAD failed: " + printed(a[0], true)}; }
    std::ifstream in(u8(f), std::ios::binary);
    std::ostringstream o;
    o << in.rdbuf();
    struct Back { Lisp& l; std::string f; ~Back() { l.folder = f; } } back{l, l.folder};
    l.folder = str(u8(f).parent_path());
    Value r;
    for (auto& v : l.read(o.str())) r = l.eval(v);
    return r;
  }, 1, 2);
  def("FINDFILE", [](Lisp& l, V& a) { const std::string f = search(l, wantStr(a[0]), false); return f.empty() ? Value() : Value::str(f); }, 1, 1);
  def("OPEN", [](Lisp& l, V& a) {
    const std::string m = lower(wantStr(a[1]));
    auto s = std::make_shared<Stream>();
    s->f.open(place(l, wantStr(a[0])), m[0] == 'r' ? std::ios::in | std::ios::binary : m[0] == 'a' ? std::ios::out | std::ios::app : std::ios::out | std::ios::trunc);
    if (!s->f) return Value();
    Value v;
    v.kind = Value::File, v.p = s;
    return v;
  }, 2, 3);
  def("CLOSE", [](Lisp&, V& a) { stream(a[0]).close(); return Value(); }, 1, 1);
  def("READ-LINE", [](Lisp&, V& a) { std::string s; if (a.empty() || !std::getline(stream(a[0]), s)) return Value(); if (!s.empty() && s.back() == '\r') s.pop_back(); return Value::str(s); }, 0, 1);
  def("READ-CHAR", [](Lisp&, V& a) { if (a.empty()) return Value(); const int c = stream(a[0]).get(); return c == EOF ? Value() : Value::num(c); }, 0, 1);
  def("WRITE-LINE", [](Lisp& l, V& a) { if (a.size() > 1) stream(a[1]) << wantStr(a[0]) << "\n"; else l.print(wantStr(a[0]) + "\n"); return a[0]; }, 1, 2);
  def("WRITE-CHAR", [](Lisp& l, V& a) { const std::string s(1, char(wantInt(a[0]))); if (a.size() > 1) stream(a[1]) << s; else l.print(s); return a[0]; }, 1, 2);
  def("VL-FILENAME-BASE", [](Lisp&, V& a) { std::string f = wantStr(a[0]); std::replace(f.begin(), f.end(), '\\', '/'); return Value::str(str(u8(f).stem())); }, 1, 1);
  def("VL-FILENAME-DIRECTORY", [](Lisp&, V& a) { const auto& f = wantStr(a[0]); const auto e = f.find_last_of("/\\"); return Value::str(e == std::string::npos ? "" : f.substr(0, e)); }, 1, 1);
  def("VL-FILENAME-EXTENSION", [](Lisp&, V& a) { const auto x = str(u8(wantStr(a[0])).extension()); return x.empty() ? Value() : Value::str(x); }, 1, 1);
  def("VL-FILE-SIZE", [](Lisp& l, V& a) { std::error_code ec; const auto n = std::filesystem::file_size(place(l, wantStr(a[0])), ec); return ec ? Value() : Value::num(static_cast<long long>(n)); }, 1, 1);

  // curves
  def("VLAX-CURVE-GETSTARTPARAM", [](Lisp& l, V& a) { return Value::real(range(curve(l, a[0])).lo); }, 1, 1);
  def("VLAX-CURVE-GETENDPARAM", [](Lisp& l, V& a) { return Value::real(range(curve(l, a[0])).hi); }, 1, 1);
  def("VLAX-CURVE-GETSTARTPOINT", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); return Value::point(pointAt(e, range(e).lo)); }, 1, 1);
  def("VLAX-CURVE-GETENDPOINT", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); return Value::point(pointAt(e, range(e).hi)); }, 1, 1);
  def("VLAX-CURVE-GETPOINTATPARAM", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const auto r = range(e); const double t = wantNumber(a[1]); return t < r.lo - 1e-9 || t > r.hi + 1e-9 ? Value() : Value::point(pointAt(e, t)); }, 2, 2);
  def("VLAX-CURVE-GETDISTATPARAM", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const auto r = range(e); const double t = wantNumber(a[1]); return t < r.lo - 1e-9 || t > r.hi + 1e-9 ? Value() : Value::real(lengthBetween(e, r.lo, std::clamp(t, r.lo, r.hi))); }, 2, 2);
  def("VLAX-CURVE-GETPOINTATDIST", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const double d = wantNumber(a[1]); return d < 0 || d > length(e) * (1 + 1e-9) ? Value() : Value::point(pointAt(e, paramAtLength(e, d))); }, 2, 2);
  def("VLAX-CURVE-GETPARAMATDIST", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const double d = wantNumber(a[1]); return d < 0 || d > length(e) * (1 + 1e-9) ? Value() : Value::real(paramAtLength(e, d)); }, 2, 2);
  def("VLAX-CURVE-GETPARAMATPOINT", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const P2 p = wantPoint(a[1]); const double t = closest(e, p); return dist(pointAt(e, t), p) > 1e-6 * (1 + p.len()) ? Value() : Value::real(t); }, 2, 2);
  def("VLAX-CURVE-GETDISTATPOINT", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); const P2 p = wantPoint(a[1]); const double t = closest(e, p); return dist(pointAt(e, t), p) > 1e-6 * (1 + p.len()) ? Value() : Value::real(lengthBetween(e, range(e).lo, t)); }, 2, 2);
  def("VLAX-CURVE-GETCLOSESTPOINTTO", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); return Value::point(pointAt(e, closest(e, wantPoint(a[1])))); }, 2, 3);
  def("VLAX-CURVE-GETFIRSTDERIV", [](Lisp& l, V& a) { auto& e = curve(l, a[0]); return Value::point(tangentAt(e, wantNumber(a[1]))); }, 2, 2);
  def("VLAX-CURVE-GETAREA", [](Lisp& l, V& a) { return Value::real(area(curve(l, a[0]))); }, 1, 1);
  def("VLAX-CURVE-ISCLOSED", [](Lisp& l, V& a) { return yes(l, isClosed(curve(l, a[0]))); }, 1, 1);

  // the few ActiveX functions that most routines lean on
  def("VLAX-ENAME->VLA-OBJECT", [](Lisp& l, V& a) { object(l, a[0]); return a[0]; }, 1, 1);
  def("VLAX-VLA-OBJECT->ENAME", first, 1, 1);
  def("VLAX-GET-ACAD-OBJECT", [](Lisp& l, V&) { return l.True(); }, 0, 0);
  def("VLAX-RELEASE-OBJECT", nothing, 1, 1);
  def("VLA-STARTUNDOMARK", nothing, 1, 1);
  def("VLA-ENDUNDOMARK", nothing, 1, 1);
  def("VLA-REGEN", nothing, 1, 2);
  def("VLA-UPDATE", nothing, 1, 1);
  def("VLA-DELETE", [](Lisp& l, V& a) { host(l).s.db.erase(object(l, a[0])); return Value(); }, 1, 1);
  def("VLAX-3D-POINT", [](Lisp&, V& a) { return a.size() > 1 ? Value::list(a) : a[0]; }, 1, 3);
  static const auto pick = [](const Value& v) { return v.kind == Value::Sym ? v.sym->name : wantStr(v); };
  def("VLAX-GET-PROPERTY", [](Lisp& l, V& a) { return get(l, a[0], pick(a[1])); }, 2, 2);
  def("VLAX-GET", [](Lisp& l, V& a) { return get(l, a[0], pick(a[1])); }, 2, 2);
  def("VLAX-PUT-PROPERTY", [](Lisp& l, V& a) { return putProperty(l, a[0], pick(a[1]), a[2]); }, 3, 3);
  def("VLAX-PUT", [](Lisp& l, V& a) { return putProperty(l, a[0], pick(a[1]), a[2]); }, 3, 3);
  def("VLAX-PROPERTY-AVAILABLE-P", [](Lisp& l, V& a) { try { return yes(l, bool(get(l, a[0], pick(a[1])))); } catch (const Error&) { return Value(); } }, 2, 3);
  property<"LAYER">(L), property<"COLOR">(L), property<"LINETYPE">(L), property<"LINETYPESCALE">(L), property<"LINEWEIGHT">(L), property<"TEXTSTRING">(L), property<"TEXTOVERRIDE">(L), property<"HEIGHT">(L), property<"ROTATION">(L), property<"RADIUS">(L), property<"DIAMETER">(L),
      property<"CLOSED">(L), property<"STYLENAME">(L), property<"XSCALEFACTOR">(L), property<"YSCALEFACTOR">(L), property<"STARTPOINT">(L), property<"ENDPOINT">(L), property<"CENTER">(L), property<"INSERTIONPOINT">(L), property<"CONSTANTWIDTH">(L);
  auto only = [&](const char* n, Builtin f) { L.def(n, f, 1, 1); };
  only("VLA-GET-AREA", getter<"AREA">), only("VLA-GET-LENGTH", getter<"LENGTH">), only("VLA-GET-ARCLENGTH", getter<"LENGTH">), only("VLA-GET-OBJECTNAME", getter<"OBJECTNAME">), only("VLA-GET-HANDLE", getter<"HANDLE">), only("VLA-GET-NAME", getter<"NAME">), only("VLA-GET-EFFECTIVENAME", getter<"EFFECTIVENAME">);
  only("VLA-GET-HASATTRIBUTES", getter<"HASATTRIBUTES">), only("VLA-GET-MEASUREMENT", getter<"MEASUREMENT">), only("VLA-GET-PATTERNNAME", getter<"PATTERNNAME">), only("VLA-GET-TAGSTRING", getter<"TAGSTRING">), only("VLA-GET-STARTANGLE", getter<"STARTANGLE">), only("VLA-GET-ENDANGLE", getter<"ENDANGLE">), only("VLA-GET-ACTIVEDOCUMENT", getter<"ACTIVEDOCUMENT">), only("VLA-GET-MODELSPACE", getter<"MODELSPACE">);
}

}  // namespace ak::draft::lisp

// ---- running one ----------------------------------------------------------------------------------------------------------------
namespace ak::draft {

using namespace lisp;

namespace {
struct Run {
  Lisp& l = Lisp::instance();
  Lisp::Host h;
  std::optional<Thread> t;
  std::optional<Error> error;

  Run(Session& s, std::function<void(Lisp&)> job) : h(s) {
    l.host = &h;
    l.stop = false;
    l.line.clear();
    t.emplace([this, job = std::move(job)] {
      auto guarded = [&](const std::function<void()>& f) {
        try { f(); return std::optional<Error>(); }
        catch (const Error& e) { return std::optional<Error>(e); }
        catch (const std::exception& e) { return std::optional<Error>(Error{e.what()}); }
      };
      error = guarded([&] {
        job(l);
        // A command left open goes on with the person.
        while (h.inner.ask() && !h.refusing) { forward(h); requests(h); }
      });
      if (h.inner.busy()) h.inner.escape();
      if (error && !l.stop) {
        l.flush();
        if (Value own = l.intern("*ERROR*")->value) {
          if (auto worse = guarded([&] { l.apply(own, {Value::str(error->what)}); })) h.s.print("; error in *error*: " + worse->what);
          if (h.inner.busy()) h.inner.escape();
        } else if (!error->quiet && !h.refusing) h.trouble(error->what);
      } else if (error) h.trouble("the routine was stopped, it went on for a minute without an end");
      l.flush();
      requests(h);
      h.over();
    });
    if (!t->ok()) h.state = Lisp::Host::Over, s.print("The routine could not be started.");
  }
  ~Run() {
    l.stop = true;
    while (wait()) reply({{}, {}, true});
    t.reset();                                             // waits for its end
    if (h.inner.busy()) h.inner.escape();
    h.s.num = h.inner.num, h.s.str = h.inner.str, h.s.previous = h.inner.previous, h.s.lastPoint = h.inner.lastPoint;
    l.host = nullptr;
    l.stop = false;
  }
  // The drawing's side: sleeps until the routine asks something (true) or is over.
  bool wait() {
    std::unique_lock k(h.m);
    auto ready = [&] { return h.state == Lisp::Host::Asking || h.state == Lisp::Host::Over; };
    if (!h.cv.wait_for(k, std::chrono::seconds(60), ready)) {
      l.stop = true;                                       // most likely it goes round in circles
      h.cv.wait(k, ready);
    }
    return h.state == Lisp::Host::Asking;
  }
  void reply(Answer a) { std::lock_guard k(h.m); h.answer = std::move(a); h.state = Lisp::Host::Answered; h.cv.notify_all(); }
};

Task<> drive(Session& s, std::function<void(Lisp&)> job) {
  if (Lisp::instance().host) throw Fail("Another routine is still running.");
  bool cancelled = false;
  std::set<Id> keep;
  {
    Run run(s, std::move(job));
    while (run.wait()) {
      if (cancelled) { run.reply({{}, {}, true}); continue; }
      Answer a;
      const Wish w = run.h.want;
      try {
        if (w.kind == Wish::Select) a.ids = co_await s.select(w.prompt);
        else if (w.kind == Wish::Forward) {
          if (w.ask.selecting) s.selection = run.h.inner.selection;
          a.r = co_await s.ask(w.ask);
        }
        else if (w.kind == Wish::Point) a.r = co_await s.askPoint(w.prompt, w.keys, w.base, {}, w.def);
        else if (w.kind == Wish::Corner) {
          const P2 o = w.base.value_or(P2{});
          Preview pv = [o, &s](P2 c, std::vector<Entity>& out) { out.push_back(makePolyline(s.rect(o, c), true)); };
          a.r = co_await s.askPoint(w.prompt, w.keys, o, pv, w.def, Session::Corner);
        }
        else if (w.kind == Wish::Dist) a.r = co_await s.askDistance(w.prompt, w.keys, w.base, w.def);
        else if (w.kind == Wish::Angle) a.r = co_await s.askAngle(w.prompt, w.keys, w.base, w.def);
        else if (w.kind == Wish::Number) a.r = co_await s.askNumber(w.prompt, w.keys, w.def);
        else if (w.kind == Wish::Text) a.r = co_await s.askText(w.prompt, w.def);
        else if (w.kind == Wish::Key) a.r = co_await s.askKey(w.prompt, w.keys, w.def);
        else if (w.kind == Wish::Entity) {
          Ask q;
          q.prompt = w.prompt, q.keys = w.keys, q.def = w.def, q.want = WantPick;
          a.r = co_await s.ask(q);
        }
      } catch (const Cancelled&) { cancelled = true; }
      a.refused = cancelled;
      run.reply(std::move(a));
    }
    keep = s.selection;
  }
  // (sssetfirst): these stay selected.
  if (s.str.count("lispkeep")) s.str.erase("lispkeep"), s.selection = keep;
  if (cancelled) throw Cancelled{};
}
// Commands that (defun c:...) made just now.
void adopt(Lisp& l) {
  for (auto& [name, file] : l.defined) {
    auto* c = Commands::instance().find(name);
    if (c && sameName(c->name, name) && c->group != "Loaded") continue;
    Commands::instance().put({name, {}, "Loaded", "From " + (file.empty() ? std::string("the command line") : str(u8(file).filename())), [name = name](Session& s) { return runLispCommand(s, name); }});
  }
}
}  // namespace

Task<> runLisp(Session& s, std::string text, std::string file) {
  const bool typed = file.empty();
  co_await drive(s, [text, file, typed](Lisp& l) {
    l.folder = typed ? "" : str(u8(file).parent_path());
    l.source = file;
    Value r;
    for (auto& v : l.read(text)) r = l.eval(v);
    if (typed && !(r.kind == Value::Sym && r.sym->name.empty())) l.print(printed(r, true) + "\n");
  });
  adopt(Lisp::instance());
}
Task<> runLispCommand(Session& s, std::string name) {
  co_await drive(s, [name](Lisp& l) {
    const Value f = l.intern("C:" + name)->value;
    if (!f) throw Error{"no function definition: C:" + name};
    l.apply(f, {});
  });
  adopt(Lisp::instance());
}

Scripts& Scripts::instance() { static Scripts s; return s; }

// Older files have one byte for each letter.
static std::string asUtf8(const std::string& t) {
  for (std::size_t i = 0; i < t.size();) {
    const auto c = static_cast<unsigned char>(t[i]);
    const std::size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
    bool ok = more < 9 && i + more < t.size() + (more == 0);
    for (std::size_t k = 1; ok && k <= more; ++k) ok = (t[i + k] & 0xC0) == 0x80;
    if (!ok) {
      std::string o;
      for (char q : t) { const auto u = static_cast<unsigned char>(q); if (u < 0x80) o += q; else o += char(0xC0 | u >> 6), o += char(0x80 | (u & 0x3F)); }
      return o;
    }
    i += more + 1;
  }
  return t;
}
LoadedScript& Scripts::load(Session& s, const std::string& path, const std::string& code) {
  const std::string text = asUtf8(code);
  std::size_t at = 0;
  while (at < files.size() && !sameName(files[at].path, path)) ++at;
  if (at == files.size()) files.push_back({path, {}, false, ""});
  const std::string kind = lower(str(u8(path).extension()));
  files[at].trouble.clear();
  auto& l = Lisp::instance();
  if (kind == ".scr") {
    std::string name = upper(str(u8(path).stem()));
    for (char& c : name) if (c == ' ') c = '-';
    auto* had = Commands::instance().find(name);
    if (had && sameName(had->name, name) && had->group != "Loaded") { files[at].trouble = name + " is a command already; give the file another name"; return files[at]; }
    Commands::instance().put({name, {}, "Loaded", "From " + str(u8(path).filename()), [path](Session& q) -> Task<> { q.ui({"scriptfile", path, {}}); co_return; }, false, false});
    files[at].commands = {name};
    return files[at];
  }
  if (kind != ".lsp" && kind != ".mnl") {
    files[at].trouble = kind == ".fas" || kind == ".vlx" ? "It is compiled for AutoCAD. " AK_APP_NAME " can only read routines as text (.lsp)." : kind == ".arx" || kind == ".grx" || kind == ".dll" || kind == ".dbx" || kind == ".zrx" ? "It is a program built for another CAD, which " AK_APP_NAME " cannot run." : AK_APP_NAME " loads .lsp and .scr files.";
    return files[at];
  }
  if (s.busy()) s.escape();
  s.str.erase("lisptrouble");
  std::erase_if(l.defined, [&](auto& d) { return sameName(d.second, path); });
  // Loading is a command of its own: a routine may ask or draw right away.
  s.str["lispcode"] = text, s.str["lispfile"] = path;
  s.start("LISPLOAD");
  files[at].commands.clear();
  for (auto& [n, f] : l.defined) if (sameName(f, path)) files[at].commands.push_back(n);
  if (s.str.count("lisptrouble")) files[at].trouble = s.str["lisptrouble"], s.str.erase("lisptrouble");
  return files[at];
}
void Scripts::forget(std::size_t i) {
  if (i >= files.size()) return;
  for (auto& c : files[i].commands) { Commands::instance().drop(c); Lisp::instance().defined.erase(c); Lisp::instance().intern("C:" + c)->value = {}; }
  files.erase(files.begin() + std::ptrdiff_t(i));
}
std::string Scripts::write() const { std::string o; for (auto& f : files) o += (f.atStart ? "start\t" : "once\t") + f.path + "\n"; return o; }
std::vector<std::pair<std::string, bool>> Scripts::read(const std::string& t) {
  std::vector<std::pair<std::string, bool>> v;
  std::istringstream f(t);
  for (std::string l; std::getline(f, l);) if (auto c = l.find('\t'); c != std::string::npos && c + 1 < l.size()) v.push_back({l.substr(c + 1), l.rfind("start", 0) == 0});
  return v;
}

void registerLisp(Commands& c) {
  c.add({"APPLOAD", {"AP"}, "File", "Load AutoLISP routines and scripts as commands", [](Session& s) -> Task<> { s.ui({"appload", "", {}}); co_return; }, false, false});
  c.add({"LISPLOAD", {}, "File", "Runs the routine that is being loaded", [](Session& s) -> Task<> {
    std::string text = std::exchange(s.str["lispcode"], ""), file = std::exchange(s.str["lispfile"], "");
    if (text.empty()) { s.print("Use APPLOAD to load a routine."); co_return; }
    co_await runLisp(s, text, file);
  }, true, false});
}

}  // namespace ak::draft
