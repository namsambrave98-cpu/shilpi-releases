#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace ak::draft {

// ---- numbers -----------------------------------------------------------------------------------

namespace {
// A plain number, a fraction, or a whole number and a fraction: "6", "1/2", "6 1/2", "6-1/2".
std::optional<double> plain(std::string s) {
  while (!s.empty() && s.front() == ' ') s.erase(s.begin());
  while (!s.empty() && s.back() == ' ') s.pop_back();
  if (s.empty()) return std::nullopt;
  auto num = [](const std::string& t) -> std::optional<double> {
    if (t.empty()) return std::nullopt;
    char* e = nullptr;
    double v = std::strtod(t.c_str(), &e);
    // strtod also takes "inf", "nan" and hex, which nobody types as a length.
    for (char c : t) if (std::isalpha((unsigned char)c) && c != 'e' && c != 'E') return std::nullopt;
    return *e ? std::nullopt : std::optional(v);
  };
  auto slash = s.find('/');
  if (slash == std::string::npos) return num(s);
  auto d = num(s.substr(slash + 1));
  std::string left = s.substr(0, slash);
  double whole = 0;
  auto sep = left.find_last_of(" -");
  if (sep != std::string::npos && sep > 0) {
    auto w = num(left.substr(0, sep));
    if (!w) return std::nullopt;
    whole = *w;
    left = left.substr(sep + 1);
  }
  auto n = num(left);
  if (!n || !d || *d == 0) return std::nullopt;
  return whole < 0 ? whole - *n / *d : whole + *n / *d;
}
}  // namespace

namespace {
double drawingMm = 0;  // millimetres in one unit of the drawing being worked on; 0 = not said
}
double setLengthUnit(double mmPerUnit) { return std::exchange(drawingMm, mmPerUnit); }

std::optional<double> parseLength(const std::string& in) {
  // A length with its unit written (5mm, 2.5m, 4'6") is brought to the drawing's unit. In a drawing
  // that has not said its unit, feet and inches come out in inches, as they always have.
  if (auto mm = ak::lengthInMm(in)) return *mm / (drawingMm > 0 ? drawingMm : (in.find_first_of("'\"") != std::string::npos ? 25.4 : 1));
  std::string s = in;
  if (s.empty()) return std::nullopt;
  auto q = s.find('\'');
  bool inch = s.back() == '"';
  if (inch) s.pop_back();
  if (q == std::string::npos) return plain(s);
  std::string f = s.substr(0, q), r = s.substr(q + 1);
  bool neg = !f.empty() && f[0] == '-';
  if (neg) f.erase(f.begin());
  auto ft = plain(f);
  if (!ft) return std::nullopt;
  if (!r.empty() && r[0] == '-') r.erase(r.begin());
  double v = *ft * 12;
  if (!r.empty()) {
    auto i = plain(r);
    if (!i) return std::nullopt;
    v += *i;
  }
  return neg ? -v : v;
}

std::optional<double> parseAngle(const std::string& s) {
  auto d = s.find('d');
  double v;
  if (d == std::string::npos) {
    std::string t = s;
    if (t.size() > 1 && t.back() == 'r') {
      t.pop_back();
      auto r = plain(t);
      return r;
    }
    auto p = plain(t);
    if (!p) return std::nullopt;
    v = *p;
  } else {
    auto deg = plain(s.substr(0, d));
    if (!deg) return std::nullopt;
    v = *deg;
    std::string r = s.substr(d + 1);
    auto m = r.find('\'');
    if (m != std::string::npos) {
      auto mn = plain(r.substr(0, m));
      if (!mn) return std::nullopt;
      double k = *mn / 60;
      r = r.substr(m + 1);
      if (!r.empty() && r.back() == '"') r.pop_back();
      if (!r.empty()) {
        auto sc = plain(r);
        if (!sc) return std::nullopt;
        k += *sc / 3600;
      }
      v += v < 0 ? -k : k;
    } else if (!r.empty()) return std::nullopt;
  }
  return v * kPi / 180;
}

static std::string trimZeros(std::string s) {
  if (s.find('.') == std::string::npos) return s;
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s == "-0" ? "0" : s;
}

std::string formatLength(double v, int lu, int prec, bool zeros) {
  char b[64];
  prec = std::clamp(prec, 0, 8);
  auto dec = [&](double x) {
    std::snprintf(b, sizeof b, "%.*f", prec, x);
    std::string s = b;
    if (std::strtod(b, nullptr) == 0 && s[0] == '-') s.erase(0, 1);
    return zeros ? s : trimZeros(s);
  };
  if (lu == 1) {
    std::snprintf(b, sizeof b, "%.*E", prec, v);
    return b;
  }
  if (lu == 2) return dec(v);
  std::string sign = v < 0 ? "-" : "";
  v = std::fabs(v);
  if (lu == 3) {
    double ft = std::floor(v / 12 + 1e-12), in = v - ft * 12;
    std::string i = dec(in);
    if (std::strtod(i.c_str(), nullptr) >= 12) ft += 1, i = dec(0);
    return sign + (ft > 0 ? std::to_string((long long)ft) + "'-" : "") + i + "\"";
  }
  // Architectural (4) and fractional (5): nearest 1/2^prec.
  long long den = 1LL << prec, k = std::llround(v * double(den));
  long long whole = k / den, n = k % den;
  while (n && n % 2 == 0) n /= 2, den /= 2;
  std::string fr = n ? std::to_string(n) + "/" + std::to_string(den) : "";
  if (lu == 5) return sign + (whole || !n ? std::to_string(whole) + (n ? " " : "") : "") + fr;
  long long ft = whole / 12, in = whole % 12;
  std::string s = sign;
  if (ft) s += std::to_string(ft) + "'-";
  if (in || !n || ft) s += std::to_string(in) + (n ? " " : "");
  return s + fr + "\"";
}

std::string formatAngle(double r, int au, int prec) {
  char b[64];
  double d = r * 180 / kPi;
  if (au == 1) {
    double a = std::fabs(d);
    long long sec = std::llround(a * 3600);
    std::snprintf(b, sizeof b, "%s%lldd%lld'%lld\"", d < 0 ? "-" : "", sec / 3600, sec / 60 % 60, sec % 60);
    return b;
  }
  if (au == 3) {
    std::snprintf(b, sizeof b, "%.*fr", prec, r);
    return b;
  }
  std::snprintf(b, sizeof b, "%.*f", prec, d);
  return trimZeros(b) + "\xC2\xB0";
}

std::optional<P2> parsePoint(const std::string& in, const std::optional<P2>& last, bool relative) {
  std::string s = in;
  if (s.empty()) return std::nullopt;
  bool rel = relative && last;
  if (s[0] == '@') {
    rel = true;
    s.erase(s.begin());
    if (s.empty()) return last;
  } else if (s[0] == '#' || s[0] == '*') {
    rel = false;
    s.erase(s.begin());
  }
  P2 o = rel ? last.value_or(P2{}) : P2{};
  auto lt = s.find('<');
  if (lt != std::string::npos) {
    auto d = parseLength(s.substr(0, lt)), a = parseAngle(s.substr(lt + 1));
    if (!d || !a) return std::nullopt;
    P2 p = polar(o, *a, *d);
    // Quarter turns land exactly.
    double q = *a / (kPi / 2);
    if (std::fabs(q - std::round(q)) < 1e-12) {
      int k = ((int(std::round(q)) % 4) + 4) % 4;
      p = o + (k == 0 ? P2{*d, 0} : k == 1 ? P2{0, *d} : k == 2 ? P2{-*d, 0} : P2{0, -*d});
    }
    return p;
  }
  auto c = s.find(',');
  if (c == std::string::npos) return std::nullopt;
  std::string y = s.substr(c + 1);
  auto c2 = y.find(',');
  if (c2 != std::string::npos) y = y.substr(0, c2);  // a height is accepted and ignored in 2D
  auto X = parseLength(s.substr(0, c)), Y = parseLength(y);
  if (!X || !Y) return std::nullopt;
  return o + P2{*X, *Y};
}

// ---- registry ------------------------------------------------------------------------------------

Commands& Commands::instance() {
  static Commands c = [] {
    Commands k;
    registerDraw(k);
    registerModify(k);
    registerLayers(k);
    registerAnnotate(k);
    registerBlocks(k);
    registerInquiry(k);
    registerView(k);
    registerLayout(k);
    registerMore(k);
    registerHatch(k);
    registerReferences(k);
    registerShapes(k);
    registerExtras(k);
    registerNest(k);
    registerPdf(k);
    registerFields(k);
    registerSpell(k);
    registerConstraints(k);
    registerLisp(k);
    return k;
  }();
  return c;
}
void Commands::add(Command c) {
  std::size_t i = list_.size();
  by_[lower(c.name)] = i;
  for (auto& a : c.aliases) by_.try_emplace(lower(a), i);
  list_.push_back(std::move(c));
}
void Commands::put(Command c) {
  const std::string k = lower(c.name);
  auto i = by_.find(k);
  if (i != by_.end() && lower(list_[i->second].name) == k) { list_[i->second] = std::move(c); return; }
  by_[k] = list_.size();
  list_.push_back(std::move(c));
}
void Commands::drop(const std::string& name) {
  const std::string k = lower(name);
  auto i = by_.find(k);
  if (i == by_.end() || lower(list_[i->second].name) != k) return;
  const std::size_t at = i->second;
  std::erase_if(by_, [&](auto& q) { return q.second == at; });
  for (auto& [n, j] : by_) if (j > at) --j;
  list_.erase(list_.begin() + std::ptrdiff_t(at));
  // A short form it had taken goes back to its first owner.
  for (std::size_t j = 0; j < list_.size(); ++j) for (auto& a : list_[j].aliases) by_.try_emplace(lower(a), j);
}
const Command* Commands::find(const std::string& n) const {
  std::string k = lower(n);
  while (!k.empty() && (k[0] == '_' || k[0] == '.' || k[0] == '\'')) k.erase(k.begin());
  if (auto o = own.find(k); o != own.end()) k = lower(o->second);
  auto i = by_.find(k);
  return i == by_.end() ? nullptr : &list_[i->second];
}
bool Commands::alias(const std::string& a, const std::string& command) {
  const std::string k = lower(a);
  if (k.empty() || k.find(' ') != std::string::npos) return false;
  if (command.empty()) return own.erase(k) > 0;
  if (!by_.count(lower(command))) return false;
  own[k] = list_[by_[lower(command)]].name;
  return true;
}
std::vector<const Command*> Commands::complete(const std::string& prefix, std::size_t limit) const {
  std::string p = lower(prefix);
  std::vector<const Command*> out;
  auto put = [&](const Command* c) {
    if (out.size() < limit && std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
  };
  if (p.empty()) return out;
  if (auto* c = find(p)) put(c);
  for (auto& c : list_) if (lower(c.name).rfind(p, 0) == 0) put(&c);
  if (p.size() > 1) for (auto& c : list_) if (lower(c.name).find(p) != std::string::npos) put(&c);
  return out;
}

// ---- session ---------------------------------------------------------------------------------------

Session::Session(Db& d, std::function<void(const std::string&)> print) : db(d), print_(std::move(print)) {}

void Session::Waiter::await_suspend(std::coroutine_handle<> h) {
  s.ask_ = std::move(q);
  s.handle_ = h;
  s.waiting_ = true;
}
Reply Session::Waiter::await_resume() {
  if (s.cancel_) throw Cancelled{};
  return std::exchange(s.reply_, {});
}

std::string Session::prompt() const {
  if (!waiting_) return "Command:";
  std::string p = ask_.prompt;
  if (!ask_.keys.empty()) {
    p += " or [";
    for (std::size_t i = 0; i < ask_.keys.size(); ++i) p += (i ? "/" : "") + ask_.keys[i];
    p += "]";
  }
  if (!ask_.def.empty()) p += " <" + ask_.def + ">";
  return p + ":";
}

bool Session::start(const std::string& name) {
  auto* c = Commands::instance().find(name);
  if (!c) {
    if (auto* v = variable(name)) {                        // a setting's name on its own asks for its value
      str["setvar"] = v->name;
      return start("SETVAR");
    }
    print("Unknown command \"" + name + "\".");
    return false;
  }
  if (busy()) escape();
  current_ = *c;
  cmd_ = &current_;
  if (current_.name != "GRIPS") last_ = current_.name;
  created.clear();
  trouble.clear();
  oneSnap = 0;
  prune();
  if (!current_.pickFirst && current_.group == "Draw") selection.clear();              // what is picked stays out of a new line or circle
  if (current_.edits) db.begin(current_.name);
  running_ = true;
  task_ = current_.run(*this);
  task_.start();
  running_ = false;
  if (task_.done()) finish();
  return true;
}

void Session::resume(Reply r) {
  if (!waiting_) return;
  waiting_ = false;
  reply_ = std::move(r);
  auto h = std::exchange(handle_, {});
  h.resume();
  if (task_ && task_.done()) finish();
}

// What following the rules did, if anything.
void Session::tell() {
  auto* m = dynamic_cast<MemDb*>(&db);
  if (m && !m->notice.empty()) print(m->notice), m->notice.clear();
}

void Session::finish() {
  Task<void> t = std::move(task_);
  bool edits = cmd_ && cmd_->edits;
  waiting_ = false;
  bool failed = false;
  try {
    t.rethrow();
  } catch (const Cancelled&) {
    print("*Cancel*");
  } catch (const Fail& f) {
    print(f.m);
    trouble = f.m;
  } catch (const std::exception& e) {
    print(std::string("The command stopped: ") + e.what());
    trouble = e.what();
    failed = true;
  }
  cancel_ = false;
  if (edits) {
    if (failed) db.rollback();
    else { db.commit(); tell(); }
  }
  cmd_ = nullptr;
  oneSnap = 0;
  crossings.clear();
  prune();
}

void Session::escape() {
  if (!busy()) {
    selection.clear();
    crossings.clear();
    return;
  }
  cancel_ = true;
  waiting_ = true;
  selection.clear();
  resume({});
  // A command that catches the cancel and asks again would trap the user.
  if (busy()) {
    task_ = {};
    if (cmd_ && cmd_->edits) { db.commit(); tell(); }
    cmd_ = nullptr;
    waiting_ = false;
    cancel_ = false;
    print("*Cancel*");
  }
}

bool Session::matchKey(const std::string& t, std::string& key) const {
  std::string l = lower(t);
  if (l.size() > 1 && l[0] == '_') l.erase(0, 1);          // "_W": the same in every language
  if (l.empty()) return false;
  auto all = ask_.keys;
  all.insert(all.end(), ask_.quiet.begin(), ask_.quiet.end());
  for (auto& k : all) {
    std::string caps;
    for (char c : k) {
      if (c == '(' || c == '=') break;
      if (std::isupper((unsigned char)c) || std::isdigit((unsigned char)c)) caps += char(std::tolower(c));
    }
    if (l == caps || l == lower(k)) { key = k; return true; }
  }
  const std::string* hit = nullptr;
  for (auto& k : all)
    if (lower(k).rfind(l, 0) == 0 && !std::isdigit((unsigned char)l[0])) {
      if (hit) return false;
      hit = &k;
    }
  if (hit) key = *hit;
  return hit != nullptr;
}

// Writes an answer down while ACTRECORD runs, but not what the answer sets off in turn.
struct Session::Noted {
  Session& s;
  Noted(Session& q, const std::optional<std::string>& a) : s(q) { if (++s.depth_ == 1 && s.recording && a) *s.recording += *a + "\n"; }
  ~Noted() { --s.depth_; }
};
static std::string exact(P2 p) { char b[80]; std::snprintf(b, sizeof b, "%.10g,%.10g", p.x, p.y); return b; }

void Session::point(P2 p) {
  if (!waiting_) return;
  Noted n(*this, "*" + exact(p));
  Reply r;
  if (ask_.want & (WantNumber | WantAngle) && !(ask_.want & WantPoint)) {
    if (!ask_.base) return;
    P2 d = p - *ask_.base;
    r.kind = Reply::Number;
    r.n = ask_.want & WantAngle ? norm2pi(d.angle()) : d.len();
    r.p = p;
    r.clicked = true;
  } else if (ask_.want & WantPoint) {
    r.kind = Reply::Point;
    r.p = p;
    r.touch = std::exchange(touch_, {});
    r.touching = touching_;
    lastPoint = p;
  } else if (ask_.want & WantPick) {
    pick(pickAt(p, pickRadius), p);
    return;
  } else return;
  oneSnap = 0;
  resume(r);
}

void Session::touch(P2 p, const Entity& e, unsigned kind) {
  touch_ = std::make_shared<const Entity>(e);
  touching_ = kind;
  point(p);
  touch_.reset();
}

Reply Session::picked() {
  Reply r;
  if (selection.size() == 1) r.kind = Reply::Pick, r.id = *selection.begin(), r.p = cursor;
  selection.clear();
  return r;
}

void Session::pick(Id id, P2 at, bool shift) {
  if (!waiting_ || !(ask_.want & WantPick)) return;
  Noted n(*this, "*" + exact(at));
  Reply r;
  r.kind = Reply::Pick;
  r.id = id;
  r.p = at;
  r.shift = shift;
  resume(r);
}

void Session::give(std::vector<Id> ids, P2 at) {
  if (!waiting_) return;
  if (!(ask_.want & WantPick)) { print("An object cannot be the answer here."); return; }
  Reply r;
  r.kind = Reply::Pick;
  r.id = ids.empty() ? 0 : ids[0];
  r.p = at;
  if (ask_.selecting) r.ids = std::move(ids);
  resume(r);
}

void Session::window(const std::vector<P2>& poly, bool crossing, bool shift) {
  if (!waiting_ || !(ask_.want & WantWindow)) return;
  std::string all = crossing ? "CP" : "WP";
  for (P2 q : poly) all += "\n*" + exact(q);
  Noted n(*this, all + "\n");
  Reply r;
  r.kind = Reply::Window;
  r.poly = poly;
  r.crossing = crossing;
  r.shift = shift;
  resume(r);
}

// Typed coordinates belong to the current UCS; a star in front means the drawing's own.
std::optional<P2> Session::typedPoint(const std::string& s, const std::optional<P2>& from, bool relative) const {
  const UcsDef& u = tables().ucs;
  if (u.plain() || s[0] == '*') return parsePoint(s, from, relative);
  auto p = parsePoint(s, from ? std::optional<P2>(u.local(*from)) : from, relative);
  return p ? std::optional<P2>(u.world(*p)) : p;
}

void Session::text(const std::string& in) {
  // What is typed with a unit is turned into this drawing's.
  struct Unit {
    double was;
    ~Unit() { setLengthUnit(was); }
  } unit{setLengthUnit(unitToMm(units::drawingUnit(tables().insunits)))};
  auto* rec = waiting_ || recording == std::nullopt ? nullptr : Commands::instance().find(in);   // starting and stopping it is no step, whatever short form did
  Noted n(*this, rec && rec->name.rfind("ACT", 0) == 0 ? std::nullopt : std::optional<std::string>(in));
  std::string s = in;
  if (!waiting_) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty()) {
      if (!last_.empty()) start(last_);
      return;
    }
    if (s[0] == '(' || (s[0] == '!' && s.size() > 1)) {    // AutoLISP, typed
      str["lispcode"] = s[0] == '!' ? s.substr(1) : s;
      str["lispfile"].clear();
      const std::string was = last_;
      start("LISPLOAD");
      last_ = was;
      return;
    }
    start(s);
    return;
  }
  if (ask_.want & WantText) {
    if (s.empty()) { Reply r; r.kind = Reply::Enter; resume(r); return; }
    std::string key;
    Reply r;
    // An option of a text question has to be typed out in full or by its capitals.
    if (!ask_.keys.empty() && matchKey(s, key)) r.kind = Reply::Key, r.s = key;
    else r.kind = Reply::Text, r.s = s;
    resume(r);
    return;
  }
  while (!s.empty() && s.front() == ' ') s.erase(s.begin());
  while (!s.empty() && s.back() == ' ') s.pop_back();
  Reply r;
  if (s.empty()) {
    r.kind = Reply::Enter;
    resume(r);
    return;
  }
  std::string key;
  if (matchKey(s, key)) {
    r.kind = Reply::Key;
    r.s = key;
    resume(r);
    return;
  }
  const bool pt = ask_.want & WantPoint;
  if (pt || ((ask_.want & (WantNumber | WantAngle)) && ask_.base)) {
    // Snap words for one point.
    static const std::pair<const char*, unsigned> words[] = {{"end", SnapEnd}, {"endp", SnapEnd}, {"mid", SnapMid}, {"cen", SnapCenter}, {"nod", SnapNode}, {"node", SnapNode},
      {"qua", SnapQuadrant}, {"quad", SnapQuadrant}, {"int", SnapIntersection}, {"ins", SnapInsertion}, {"per", SnapPerpendicular}, {"perp", SnapPerpendicular},
      {"tan", SnapTangent}, {"nea", SnapNearest}, {"near", SnapNearest}, {"gcen", SnapGeoCenter}, {"app", SnapAppInt}, {"ext", SnapExtension}, {"par", SnapParallel}, {"non", 1u << 31}, {"none", 1u << 31}};
    for (auto& [w, m] : words)
      if (lower(s) == w) {
        oneSnap = m;
        return;
      }
    auto p = typedPoint(s, ask_.base ? ask_.base : lastPoint, relativeInput && ask_.base);
    // Relative points measure from the last point given, as typed coordinates always have.
    if (s[0] == '@') p = typedPoint(s, lastPoint, false);
    if (p) {
      point(*p);
      return;
    }
  }
  if (pt) {
    if (lower(s) == "from" || lower(s) == "m2p" || lower(s) == "mtp") {
      r.kind = Reply::Text;
      r.s = lower(s) == "from" ? "from" : "m2p";
      resume(r);
      return;
    }
    if (ask_.want & WantAngle) {
      if (auto a = parseAngle(s)) {
        r.kind = Reply::Number;
        r.n = *a;
        resume(r);
        return;
      }
      print("Requires a valid angle or two points.");
      return;
    }
    // ZOOM 2x, .5x, 3
    if (cmd_ && cmd_->name == "ZOOM" && !ask_.base) if (const double f = std::atof(s.c_str()); f > 0 && s.find_first_not_of("0123456789.xXpP") == std::string::npos) {
      r.kind = Reply::Text;
      r.s = s;
      resume(r);
      return;
    }
    // A bare number goes that far towards the cursor.
    auto d = parseLength(s);
    if (d && (ask_.want & WantNumber)) {
      r.kind = Reply::Number;
      r.n = *d;
      resume(r);
      return;
    }
    if (d && ask_.base) {
      P2 u = (cursor - *ask_.base).unit();
      if (u.len() > 0.5) {
        point(*ask_.base + u * *d);
        return;
      }
    }
    print("Point or option keyword required.");
    return;
  }
  if (ask_.want & WantAngle) {
    if (auto a = parseAngle(s)) {
      r.kind = Reply::Number;
      r.n = *a;
      resume(r);
      return;
    }
    print("Requires a valid angle.");
    return;
  }
  if (ask_.want & WantNumber) {
    if (auto d = parseLength(s)) {
      r.kind = Reply::Number;
      r.n = *d;
      resume(r);
      return;
    }
    print("Requires a number.");
    return;
  }
  if (ask_.want & WantPick) {
    r.kind = Reply::Text;
    r.s = lower(s);
    // Coordinates typed at a pick prompt pick there.
    if (auto p = typedPoint(s, lastPoint, false)) {
      pick(pickAt(*p, pickRadius), *p);
      return;
    }
    if (ask_.selecting) { resume(r); return; }
    print("Select an object or an option.");
    return;
  }
  print("Invalid option keyword.");
}

void Session::script(const std::string& in) {
  std::string tok;
  auto send = [&] {
    if (!tok.empty()) text(tok);
    tok.clear();
  };
  for (std::size_t i = 0; i < in.size(); ++i) {
    char c = in[i];
    if (c == ';' || c == '\n') {
      bool had = !tok.empty();
      bool wasText = wantsText();
      send();
      if (!had || (!wasText && c == ';')) { if (busy() && !had) enter(); else if (busy() && c == ';' && had) enter(); }
    } else if (c == ' ' && !wantsText()) send();
    else tok += c;
  }
  send();
}

std::vector<Entity> Session::preview() const {
  std::vector<Entity> out;
  if (!waiting_) return out;
  if (ask_.preview) ask_.preview(cursor, out);
  else if (ask_.base && ask_.band) out.push_back(makeLine(*ask_.base, cursor));
  return out;
}

void Session::prune() {
  std::erase_if(selection, [&](Id i) { return !db.get(i); });
  std::erase_if(previous, [&](Id i) { return !db.get(i); });
}

Id Session::pickAt(P2 p, double r) const {
  Box2 b;
  b.add(p);
  b = b.grown(r);
  Id best = 0;
  double bd = 1e300;
  int bestRank = 3;
  for (Id id : db.inBox(b)) {
    const Entity* e = db.get(id);
    if (!wanted(*e)) continue;
    double d = pickDistance(*e, tables(), p, r);
    if (d > r) continue;
    // Lines win over filled areas; among equals the nearer, then the one on top.
    int rank = e->type == EType::Hatch || e->type == EType::Wipeout ? 2 : e->isCurve() ? 0 : 1;
    if (rank < bestRank || (rank == bestRank && d <= bd + r * 0.25)) best = id, bd = d, bestRank = rank;
  }
  return best;
}

std::vector<Id> Session::pickWindow(const std::vector<P2>& poly, bool crossing) const {
  std::vector<Id> out;
  Box2 b;
  for (auto p : poly) b.add(p);
  for (Id id : db.inBox(b)) {
    const Entity* e = db.get(id);
    if (!wanted(*e)) continue;
    bool hit;
    if (e->type == EType::Insert || e->type == EType::Dimension || e->type == EType::Leader) {
      auto parts = expand(*e, tables());
      if (crossing) hit = std::any_of(parts.begin(), parts.end(), [&](const Entity& q) { return crossed(q, poly); });
      else hit = !parts.empty() && std::all_of(parts.begin(), parts.end(), [&](const Entity& q) { return windowed(q, poly); });
    } else hit = crossing ? crossed(*e, poly) : windowed(*e, poly);
    if (hit) out.push_back(id);
  }
  return out;
}

Id Session::add(Entity e, bool cur) {
  if (cur) {
    e.props = tables().current;
    if (autoLayer && cmd_) {
      auto to = autoLayers.find(cmd_->name);
      if (to == autoLayers.end()) to = autoLayers.find(e.type == EType::Dimension || e.type == EType::Leader ? "DIM" : e.type == EType::Text || e.type == EType::MText ? "TEXT" : e.type == EType::Hatch ? "HATCH" : "");
      if (to != autoLayers.end() && !to->second.empty()) {
        if (!tables().layer(to->second)) { Tables t = tables(); LayerDef l; l.name = to->second; t.layers.push_back(l); db.setTables(t); }
        e.props.layer = tables().layer(to->second)->name;
      }
    }
  }
  // What is drawn or pasted while a block is open for editing belongs to it. What comes of an object that was there stays what it was.
  if (tables().open && e.group.empty() && (cur || (cmd_ && cmd_->name.rfind("PASTE", 0) == 0))) e.group = kOpenBlock;
  Id id = db.add(std::move(e));
  if (tables().open) if (auto *q = db.get(id), *ref = db.get(tables().open.ref); q->group == kOpenBlock && ref && q->space != ref->space) { Entity k = *q; k.group.clear(); db.set(id, std::move(k)); }
  created.push_back(id);
  return id;
}

std::string Session::len(double v) const { return formatLength(v, tables().lunits, tables().luprec); }
std::string Session::ang(double r) const {
  std::string s = formatAngle(r, tables().aunits, tables().auprec);
  if (s.size() > 2 && s.substr(s.size() - 2) == "\xC2\xB0") s.resize(s.size() - 2);
  return s;
}
std::string Session::pt(P2 p) const { p = tables().ucs.local(p); return "X = " + len(p.x) + "  Y = " + len(p.y); }
std::string Session::color(const Entity& e) const { return colorName(e.props); }

// ---- questions ---------------------------------------------------------------------------------------

Task<Reply> Session::askPoint(std::string prompt, std::vector<std::string> keys, std::optional<P2> base, Preview pv, std::string def, unsigned how) {
  for (;;) {
    Ask q;
    q.prompt = prompt;
    q.keys = keys;
    q.def = def;
    q.want = WantPoint;
    q.base = base;
    q.preview = pv;
    q.corner = how & Corner;
    q.loose = how & Loose;
    Reply r = co_await ask(std::move(q));
    if (r.kind == Reply::Text && r.s == "from") {
      Reply b = co_await askPoint("Base point");
      if (b.kind != Reply::Point) continue;
      Reply o = co_await askPoint("<Offset>", {}, b.p);
      if (o.kind != Reply::Point) continue;
      co_return o;
    }
    if (r.kind == Reply::Text && r.s == "m2p") {
      Reply a = co_await askPoint("First point of mid");
      if (a.kind != Reply::Point) continue;
      Reply b = co_await askPoint("Second point of mid", {}, a.p);
      if (b.kind != Reply::Point) continue;
      Reply o;
      o.kind = Reply::Point;
      o.p = (a.p + b.p) * 0.5;
      lastPoint = o.p;
      co_return o;
    }
    co_return r;
  }
}

Task<Reply> Session::askDistance(std::string prompt, std::vector<std::string> keys, std::optional<P2> base, std::string def, Preview pv) {
  Ask q;
  q.prompt = prompt;
  q.keys = keys;
  q.def = def;
  q.base = base;
  q.preview = pv;
  q.want = WantNumber | (base ? 0u : unsigned(WantPoint));
  Reply r = co_await ask(std::move(q));
  if (r.kind == Reply::Point) {
    P2 a = r.p;
    Ask q2;
    q2.prompt = "Specify second point";
    q2.want = WantNumber;
    q2.base = a;
    r = co_await ask(std::move(q2));
  }
  co_return r;
}

Task<Reply> Session::askAngle(std::string prompt, std::vector<std::string> keys, std::optional<P2> base, std::string def, Preview pv) {
  Ask q;
  q.prompt = prompt;
  q.keys = keys;
  q.def = def;
  q.base = base;
  q.preview = pv;
  q.want = WantAngle | (base ? 0u : unsigned(WantPoint));
  Reply r = co_await ask(std::move(q));
  if (r.kind == Reply::Point) {  // two points give an angle
    Ask q2;
    q2.prompt = "Specify second point";
    q2.want = WantAngle;
    q2.base = r.p;
    r = co_await ask(std::move(q2));
  }
  co_return r;
}

Task<Reply> Session::askNumber(std::string prompt, std::vector<std::string> keys, std::string def) {
  Ask q;
  q.prompt = prompt;
  q.keys = keys;
  q.def = def;
  q.want = WantNumber;
  co_return co_await ask(std::move(q));
}

Task<Reply> Session::askText(std::string prompt, std::string def, std::vector<std::string> keys) {
  Ask q;
  q.prompt = prompt;
  q.def = def;
  q.keys = keys;
  q.want = WantText;
  co_return co_await ask(std::move(q));
}

Task<Reply> Session::askKey(std::string prompt, std::vector<std::string> keys, std::string def) {
  Ask q;
  q.prompt = prompt;
  q.keys = keys;
  q.def = def;
  q.want = 0;
  Reply r = co_await ask(std::move(q));
  if (r.kind == Reply::Enter) r.kind = Reply::Key, r.s = def;
  co_return r;
}

Task<Reply> Session::askEntity(std::string prompt, std::vector<std::string> keys, bool windows, std::string def, Preview pv) {
  Ask q;
  q.prompt = prompt;
  q.keys = keys;
  q.def = def;
  q.preview = pv;
  q.want = WantPick | (windows ? unsigned(WantWindow) : 0u);
  for (;;) {
    Reply r = co_await ask(q);
    if (windows || r.kind != Reply::Pick || r.id) co_return r;
    print("Nothing there. Pick again, or press Enter to stop.");
  }
}

Task<std::vector<Id>> Session::select(std::string prompt, bool usePicked) {
  std::vector<Id> set;
  auto finishSet = [&] {
    previous = set;
    return set;
  };
  if (usePicked && !selection.empty()) {
    int locked = 0;
    for (Id i : selection) {
      if (db.editable(i)) set.push_back(i);
      else ++locked;
    }
    if (locked) print(std::to_string(locked) + " on a locked layer.");
    if (!set.empty()) {
      print(std::to_string(set.size()) + " found");
      selection.clear();
      co_return finishSet();
    }
  }
  selection.clear();
  bool removing = false;
  std::vector<std::vector<Id>> steps;
  auto apply = [&](const std::vector<Id>& picked, bool remove) {
    const auto ids = db.withGroups(picked);
    steps.push_back(set);
    int n = 0, dup = 0, locked = 0;
    for (Id i : ids) {
      if (!db.editable(i)) { ++locked; continue; }
      auto it = std::find(set.begin(), set.end(), i);
      if (remove) { if (it != set.end()) set.erase(it), ++n; }
      else if (it == set.end()) set.push_back(i), ++n;
      else ++dup;
    }
    std::string m = std::to_string(n + dup) + (remove ? " removed" : " found");
    if (dup) m += " (" + std::to_string(dup) + " duplicate)";
    if (set.size() != std::size_t(n) || dup || remove) m += ", " + std::to_string(set.size()) + " total";
    print(m);
    if (locked) print(std::to_string(locked) + (locked == 1 ? " was" : " were") + " on a locked layer.");
    selection = std::set<Id>(set.begin(), set.end());
  };
  for (;;) {
    Ask q;
    q.prompt = removing ? "Remove objects" : prompt;
    q.want = WantPick | WantWindow;
    q.selecting = true;
    Reply r = co_await ask(std::move(q));
    if (r.kind == Reply::Enter) break;
    if (r.kind == Reply::Pick) {
      if (!r.ids.empty()) apply(r.ids, removing);
      else if (r.id) apply({r.id}, removing != r.shift);
      else print("0 found");
      continue;
    }
    if (r.kind == Reply::Window) {
      if (r.crossing) crossings.push_back(r.poly);
      apply(pickWindow(r.poly, r.crossing), removing != r.shift);
      continue;
    }
    if (r.kind != Reply::Text) continue;
    const std::string w = r.s;
    if (w == "w" || w == "window" || w == "c" || w == "crossing") {
      bool cr = w[0] == 'c';
      Reply a = co_await askPoint("Specify first corner");
      if (a.kind != Reply::Point) continue;
      P2 o = a.p;
      Reply b = co_await askPoint("Specify opposite corner", {}, o, [o](P2 c, std::vector<Entity>& out) { out.push_back(makePolyline({o, {c.x, o.y}, c, {o.x, c.y}}, true)); }, "", Corner);
      if (b.kind != Reply::Point) continue;
      std::vector<P2> poly{o, {b.p.x, o.y}, b.p, {o.x, b.p.y}};
      if (cr) crossings.push_back(poly);
      apply(pickWindow(poly, cr), removing);
    } else if (w == "wp" || w == "wpolygon" || w == "cp" || w == "cpolygon" || w == "f" || w == "fence") {
      std::vector<P2> poly;
      bool fence = w[0] == 'f', cr = w[0] == 'c';
      Reply a = co_await askPoint(fence ? "Specify first fence point" : "First polygon point");
      while (a.kind == Reply::Point) {
        poly.push_back(a.p);
        auto pv = [poly, fence](P2 c, std::vector<Entity>& out) {
          auto q2 = poly;
          q2.push_back(c);
          out.push_back(makePolyline(q2, !fence));
        };
        a = co_await askPoint(fence ? "Specify next fence point" : "Specify endpoint of line", {"Undo"}, poly.back(), pv);
        if (a.key("Undo") && poly.size() > 1) {
          poly.pop_back();
          P2 back = poly.back();
          poly.pop_back();
          a.kind = Reply::Point;
          a.p = back;
        }
      }
      if (fence && poly.size() > 1) {
        std::vector<Id> ids;
        for (Id i : db.order()) if (db.visible(i) && fenced(*db.get(i), poly)) ids.push_back(i);
        apply(ids, removing);
      } else if (!fence && poly.size() > 2) {
        if (cr) crossings.push_back(poly);
        apply(pickWindow(poly, cr), removing);
      }
    } else if (w == "l" || w == "last") {
      Id last = 0;
      for (Id i : db.order()) if (db.visible(i)) last = std::max(last, i);
      if (last) apply({last}, removing);
    } else if (w == "p" || w == "previous") {
      if (previous.empty()) print("No previous selection set.");
      else apply(std::vector<Id>(previous), removing);
    } else if (w == "all") {
      std::vector<Id> ids;
      for (Id i : db.order()) if (db.visible(i)) ids.push_back(i);
      apply(ids, removing);
    } else if (w == "r" || w == "remove") removing = true;
    else if (w == "a" || w == "add") removing = false;
    else if (w == "u" || w == "undo") {
      if (!steps.empty()) {
        set = steps.back();
        steps.pop_back();
        selection = std::set<Id>(set.begin(), set.end());
      }
    } else print("*Invalid selection* Expects a point or Window/Last/Crossing/ALL/Fence/WPolygon/CPolygon/Add/Remove/Previous/Undo");
  }
  selection.clear();
  co_return finishSet();
}

}  // namespace ak::draft
