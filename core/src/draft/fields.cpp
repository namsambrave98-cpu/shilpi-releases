#include <akriti/draft/engine.hpp>
#include <akriti/draft/fields.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/pdf.hpp>
#include <akriti/draft/sheetset.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>

namespace ak::draft {

namespace {
using Ents = std::vector<Entity>;
struct Unit { const char* name; double perInch; const char* shows; };
const Unit kUnits[] = {{"mm", 25.4, " mm"}, {"cm", 2.54, " cm"}, {"m", 0.0254, " m"}, {"km", 0.0000254, " km"}, {"in", 1, " in"}, {"ft", 1.0 / 12, " ft"}, {"yd", 1.0 / 36, " yd"}};

std::vector<std::string> wordsOf(const std::string& s) {
  std::vector<std::string> w;
  for (std::size_t i = 0; i < s.size();) {
    while (i < s.size() && s[i] == ' ') ++i;
    std::size_t e = std::min(s.find(' ', i), s.size());
    if (e > i) w.push_back(s.substr(i, e - i));
    i = e;
  }
  return w;
}
// "m2:2" or "ft:1" or ":3": which unit, how many places, and whether its name is left out ("m2:2-").
struct Look { const Unit* unit = nullptr; int places = -1; bool bare = false, square = false; bool ok = false; };
Look lookOf(std::string w) {
  Look l;
  if (!w.empty() && w.back() == '-') l.bare = true, w.pop_back();
  if (auto c = w.find(':'); c != std::string::npos) {
    l.places = std::clamp(std::atoi(w.c_str() + c + 1), 0, 8);
    w.resize(c);
    l.ok = true;
  }
  w = lower(w);
  if (w.size() > 2 && w.rfind("sq", 0) == 0) w = w.substr(2) + "2";
  if (!w.empty() && w.back() == '2') l.square = true, w.pop_back();
  for (auto& u : kUnits) if (w == u.name) l.unit = &u, l.ok = true;
  if (!w.empty() && !l.unit) l.ok = false;
  return l;
}
std::string plainNumber(double v, int places) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  std::string s = b;
  if (s.find_first_not_of("-0.") == std::string::npos && s[0] == '-') s.erase(0, 1);
  return s;
}
std::string measure(double v, int power, const Look& l, const Tables& t) {
  if (!l.unit) {
    if (power == 1) return l.places < 0 ? formatLength(v, t.lunits, t.luprec) : formatLength(v, t.lunits, l.places);
    return plainNumber(v, l.places < 0 ? std::min(t.luprec, 4) : l.places);
  }
  const double k = l.unit->perInch / unitsPerInch(t);
  return plainNumber(v * std::pow(k, power), l.places < 0 ? 2 : l.places) + (l.bare ? "" : std::string(l.unit->shows) + (power == 2 ? "\xC2\xB2" : ""));
}
const Entity* sourceOf(const MemDb& db, const Entity& host, std::size_t n) { return n < host.sources.size() ? db.get(host.sources[n]) : nullptr; }

std::optional<std::string> one(const std::string& code, const MemDb& db, const Entity& host) {
  auto w = wordsOf(code);
  if (w.empty()) return {};
  const Tables& t = db.tables();
  const std::string kind = lower(w[0]);
  const std::string rest = code.size() > w[0].size() ? code.substr(code.find(w[0]) + w[0].size() + 1) : "";
  if (kind == "date") return dateText(rest);
  if (kind == "file" || kind == "filename" || kind == "path") {
    if (db.file.empty()) return "Drawing";
    const std::filesystem::path p(std::u8string(db.file.begin(), db.file.end()));
    auto u = kind == "file" ? p.stem().u8string() : kind == "path" ? p.u8string() : p.filename().u8string();
    return std::string(u.begin(), u.end());
  }
  if (kind.rfind("set", 0) == 0) return SheetSet::current().field(kind, db.file, host.space);
  if (kind == "sheet" || kind == "sheetnumber" || kind == "sheets") {
    if (kind == "sheets") return std::to_string(t.layouts.size());
    if (kind == "sheet") return host.space.empty() ? "Model" : host.space;
    for (std::size_t i = 0; i < t.layouts.size(); ++i) if (t.layouts[i].name == host.space) return std::to_string(i + 1);
    return "0";
  }
  if (kind == "count") {                                   // how often a block is used in the model
    if (rest.empty()) return {};
    std::size_t n = 0;
    for (Id i : db.orderOf("")) if (auto* e = db.get(i); e->type == EType::Insert && sameName(e->block, rest)) ++n;
    return std::to_string(n);
  }
  // The rest measure objects: all its sources together, or the ones "@2" or "@2-4" name.
  std::size_t from = 0, to = host.sources.size();
  Look look;
  for (std::size_t i = 1; i < w.size(); ++i) {
    if (w[i][0] == '@') {
      from = std::size_t(std::max(1, std::atoi(w[i].c_str() + 1))) - 1;
      auto d = w[i].find('-');
      to = d == std::string::npos ? from + 1 : std::size_t(std::max(1, std::atoi(w[i].c_str() + d + 1)));
    } else if (Look l = lookOf(w[i]); l.ok) look = l;
    else return {};
  }
  static const char* const known[] = {"area", "length", "perimeter", "radius", "diameter", "width", "height", "x", "y", "layer", "block", "scale", "contents", "linetype", "color"};
  if (std::none_of(std::begin(known), std::end(known), [&](auto* k) { return kind == k; })) return {};
  double sum = 0;
  int power = 1;
  if (from >= to) return "####";
  for (std::size_t i = from; i < to; ++i) {
    const Entity* e = sourceOf(db, host, i);
    if (!e) return "####";
    if (kind == "area") { power = 2; sum += area(*e); }
    else if (kind == "length" || kind == "perimeter") sum += length(*e);
    else if (kind == "radius" || kind == "diameter") { if (e->type != EType::Circle && e->type != EType::Arc) return "####"; sum += e->radius * (kind == "diameter" ? 2 : 1); }
    else if (kind == "width" || kind == "height") { Box2 b = db.box(host.sources[i]); if (!b.valid()) return "####"; sum += kind == "width" ? b.hi.x - b.lo.x : b.hi.y - b.lo.y; }
    else if (kind == "x" || kind == "y") sum = kind == "x" ? t.ucs.local(e->p()).x : t.ucs.local(e->p()).y;
    else if (kind == "layer") return e->props.layer;
    else if (kind == "linetype") return e->props.linetype;
    else if (kind == "color") return colorName(e->props);
    else if (kind == "block") return e->type == EType::Insert ? e->block : "####";
    else if (kind == "contents") return e->text;
    else {                                                 // the scale of a viewport
      if (e->type != EType::Viewport || !(e->patternScale > 0)) return "####";
      const LayoutDef* l = nullptr;
      for (auto& q : t.layouts) if (q.name == e->space) l = &q;
      // Paper units may be inches and the model millimetres: compare real sizes.
      const double k = e->patternScale * (l ? l->unit : 1) / (25.4 / unitsPerInch(t));
      const double q = k >= 1 ? k : 1 / k, r = std::fabs(q - std::round(q)) < 0.005 * q ? std::round(q) : q;
      const std::string n = plainNumber(r, r == std::round(r) ? 0 : 2);
      return k >= 1 && r != 1 ? n + ":1" : "1:" + n;
    }
  }
  return measure(sum, power, look, t);
}
// Each %<...>% in turn.
template <class F> std::string replaced(const std::string& s, F&& f) {
  std::string o;
  for (std::size_t i = 0; i < s.size();) {
    const std::size_t a = s.find("%<", i), b = a == std::string::npos ? a : s.find(">%", a + 2);
    if (b == std::string::npos) { o += s.substr(i); break; }
    o += s.substr(i, a - i) + f(s.substr(a + 2, b - a - 2));
    i = b + 2;
  }
  return o;
}
bool measures(const std::string& s) {                      // needs an object
  bool any = false;
  replaced(s, [&](const std::string& c) {
    auto w = wordsOf(c);
    for (auto& k : fieldKinds()) if (k.object && !w.empty() && lower(w[0]) == lower(wordsOf(k.code)[0])) any = true;
    return std::string();
  });
  return any;
}
bool dated(const std::string& s) { bool d = false; replaced(s, [&](const std::string& c) { auto w = wordsOf(c); d |= !w.empty() && lower(w[0]) == "date"; return std::string(); }); return d; }
// Something of the sheet set, and no set is open that knows this sheet: what it said stays.
bool away(const std::string& s, const MemDb& db, const Entity& host) {
  bool a = false;
  replaced(s, [&](const std::string& c) { auto w = wordsOf(c); a |= !w.empty() && lower(w[0]).rfind("set", 0) == 0 && !one(c, db, host); return std::string(); });
  return a;
}
}  // namespace

const std::vector<FieldKind>& fieldKinds() {
  static const std::vector<FieldKind> k{
      {"Area", "The area of one or more shapes together", "Area", true},
      {"Length", "The length or outline of one or more objects together", "Length", true},
      {"Radius", "The radius of a circle or arc", "Radius", true},
      {"Diameter", "The diameter of a circle or arc", "Diameter", true},
      {"Width", "How wide an object is", "Width", true},
      {"Height", "How high an object is", "Height", true},
      {"X", "Where an object is, across", "X", true},
      {"Y", "Where an object is, up", "Y", true},
      {"Layer", "The layer of an object", "Layer", true},
      {"Block", "The name of a block", "Block", true},
      {"Contents", "What another text says", "Contents", true},
      {"View scale", "The scale of a viewport", "Scale", true},
      {"Block count", "How often a block is used", "Count ", false},
      {"Date", "Today's date", "Date dd/MM/yyyy", false},
      {"Sheet name", "The name of the sheet it lies on", "Sheet", false},
      {"Sheet number", "The place of the sheet among the tabs", "SheetNumber", false},
      {"Sheets", "How many sheets there are", "Sheets", false},
      {"Number in the sheet set", "The number the sheet set gives this sheet", "SetNumber", false},
      {"Title in the sheet set", "The title the sheet set gives this sheet", "SetTitle", false},
      {"Group in the sheet set", "The group this sheet belongs to", "SetGroup", false},
      {"Name of the sheet set", "The name of the whole set", "SetName", false},
      {"About the sheet set", "The line that describes the set", "SetAbout", false},
      {"Sheets in the set", "How many sheets the set has", "SetCount", false},
      {"File name", "The name of the drawing", "File", false},
      {"File path", "Where the drawing is saved", "Path", false}};
  return k;
}

bool hasField(const std::string& s) {
  auto a = s.find("%<");
  return a != std::string::npos && s.find(">%", a + 2) != std::string::npos;
}
std::string workOut(const std::string& s, const MemDb& db, const Entity& host) {
  return replaced(s, [&](const std::string& c) { auto r = one(c, db, host); return r ? *r : std::string("####"); });
}
bool refreshFields(Entity& e, const MemDb& db, bool dates) {
  bool any = false;
  auto fresh = [&](std::string& shown, std::string& field) {
    if (field.empty() || (!dates && dated(field)) || away(field, db, e)) return;
    std::string now = workOut(field, db, e);
    if (now != shown) shown = std::move(now), any = true;
  };
  fresh(e.text, e.field);
  if (any) e.raw.clear();
  for (auto& a : e.attribs) fresh(a.value, a.field);
  return any;
}

std::string dateText(const std::string& format) {
  const std::time_t now = std::time(nullptr);
  std::tm t{};
#ifdef _WIN32
  localtime_s(&t, &now);
#else
  localtime_r(&now, &t);
#endif
  static const char* const months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
  static const char* const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  const std::string f = format.find_first_not_of(' ') == std::string::npos ? "dd/MM/yyyy" : format;
  std::string o;
  auto two = [](int v) { return (v < 10 ? "0" : "") + std::to_string(v); };
  for (std::size_t i = 0; i < f.size();) {
    std::size_t n = 1;
    while (i + n < f.size() && f[i + n] == f[i]) ++n;
    const int h = t.tm_hour % 12 ? t.tm_hour % 12 : 12;
    switch (f[i]) {
      case 'd': o += n > 3 ? days[t.tm_wday] : n == 3 ? std::string(days[t.tm_wday]).substr(0, 3) : n == 2 ? two(t.tm_mday) : std::to_string(t.tm_mday); break;
      case 'M': o += n > 3 ? months[t.tm_mon] : n == 3 ? std::string(months[t.tm_mon]).substr(0, 3) : n == 2 ? two(t.tm_mon + 1) : std::to_string(t.tm_mon + 1); break;
      case 'y': o += n > 2 ? std::to_string(t.tm_year + 1900) : two(t.tm_year % 100); break;
      case 'H': o += n > 1 ? two(t.tm_hour) : std::to_string(t.tm_hour); break;
      case 'h': o += n > 1 ? two(h) : std::to_string(h); break;
      case 'm': o += n > 1 ? two(t.tm_min) : std::to_string(t.tm_min); break;
      case 's': o += n > 1 ? two(t.tm_sec) : std::to_string(t.tm_sec); break;
      case 't': o += t.tm_hour < 12 ? "am" : "pm"; break;
      default: o += f.substr(i, n);
    }
    i += n;
  }
  return o;
}

// ---- keeping them right as the drawing changes --------------------------------------------------------------------
bool MemDb::updateFields(bool dates) {
  bool any = false;
  std::vector<Id> ids;
  for (auto& [id, i] : items_) if (i.e->fielded()) ids.push_back(id);
  for (Id id : ids) { Entity e = *get(id); if (refreshFields(e, *this, dates)) set(id, std::move(e)), any = true; }
  return any;
}
void MemDb::followFields() {
  std::vector<Id> fresh;
  for (auto& [id, was] : before_) if (!was && get(id)) fresh.push_back(id);
  std::vector<std::pair<Id, Ptr>> seen(before_.begin(), before_.end());
  for (auto& [id, was] : seen) {
    const Entity* is = get(id);
    if (!is || is == was.get()) continue;
    const bool words = hasField(is->text) && (is->type == EType::Text || is->type == EType::MText);
    const bool parts = std::any_of(is->attribs.begin(), is->attribs.end(), [](auto& a) { return hasField(a.value); }) && is->type == EType::Insert;
    if (!words && !parts && !is->fielded()) continue;
    Entity e = *is;
    // Typed as a field, or written over with ordinary words.
    if (words) e.field = e.text;
    else if (!e.field.empty() && was && was->field == e.field && was->text != e.text) e.field.clear();
    for (std::size_t i = 0; i < e.attribs.size(); ++i) {
      auto& a = e.attribs[i];
      if (hasField(a.value) && e.type == EType::Insert) a.field = a.value;
      else if (!a.field.empty() && was && i < was->attribs.size() && was->attribs[i].field == a.field && was->attribs[i].value != a.value) a.field.clear();
    }
    if (!was) {
      // A copy: it measures the copies of what it measured, when those were copied with it.
      for (Id& s : e.sources) {
        const Entity* o = get(s);
        if (!o) continue;
        Id twin = 0;
        int n = 0;
        for (Id f : fresh) if (f != id && f != s && get(f)->type == o->type && std::fabs(area(*get(f)) - area(*o)) < 1e-6 * (1 + area(*o)) && std::fabs(length(*get(f)) - length(*o)) < 1e-6 * (1 + length(*o))) twin = f, ++n;
        if (n == 1 && std::find(fresh.begin(), fresh.end(), s) == fresh.end()) s = twin;
      }
    }
    if (e.sources.empty() && !e.field.empty() && measures(e.field)) {   // came without what it measured: keep the words
      if (words) refreshFields(e, *this);
      e.field.clear();
    }
    refreshFields(e, *this);
    if (!e.fielded() && e.type != EType::Hatch) e.sources.clear();
    if (!(e == *is)) set(id, std::move(e));
  }
  if (!before_.empty() || tables_ != now_.t0) updateFields(false);
}

namespace {
Task<> cmdField(Session& s) {
  std::string code = s.str["fieldcode"];                   // chosen in the window
  std::vector<Id> from;
  s.str["fieldcode"].clear();
  if (code.empty()) {
    std::vector<std::string> keys{"Area", "Length", "Object", "Date", "File", "Sheet", "Count", "Scale", "Write"};
    Reply k = co_await s.askKey("Enter kind of field", keys, "Area");
    if (k.key("Date")) {
      Reply f = co_await s.askText("Enter date format", "dd/MM/yyyy");
      code = "%<Date " + (f.kind == Reply::Text ? f.s : std::string("dd/MM/yyyy")) + ">%";
    } else if (k.key("File")) {
      std::vector<std::string> q{"Name", "Extension", "Path"};
      Reply f = co_await s.askKey("Show", q, "Name");
      code = f.key("Path") ? "%<Path>%" : f.key("Extension") ? "%<FileName>%" : "%<File>%";
    } else if (k.key("Sheet")) {
      std::vector<std::string> q{"Name", "Position", "Total"};
      Reply f = co_await s.askKey("Show", q, "Name");
      code = f.key("Position") ? "%<SheetNumber>%" : f.key("Total") ? "%<Sheets>%" : "%<Sheet>%";
    } else if (k.key("Count")) {
      Reply f = co_await s.askText("Enter block name to count");
      if (f.kind != Reply::Text) co_return;
      if (!s.tables().block(f.s)) throw Fail("There is no block \"" + f.s + "\".");
      code = "%<Count " + f.s + ">%";
    } else if (k.key("Scale")) code = "%<Scale>%";
    else if (k.key("Object")) {
      std::vector<std::string> q{"LAyer", "Block", "Radius", "Diameter", "Width", "Height", "X", "Y", "Contents"};
      Reply f = co_await s.askKey("Show", q, "LAyer");
      std::string w = "Layer";
      for (auto& p : q) if (f.key(p.c_str()) && p != "LAyer") w = p;
      code = "%<" + w + ">%";
    } else if (k.key("Write")) {
      Reply f = co_await s.askText("Enter text with fields, like %<Area m2:2>%");
      if (f.kind != Reply::Text) co_return;
      code = f.s;
    } else {
      const bool sq = !k.key("Length");
      code = sq ? "%<Area" : "%<Length";
      std::vector<std::string> q{"Drawing", "MM", "CM", "Metres", "Feet", "Inches"};
      Reply f = co_await s.askKey("Show it in", q, "Drawing");
      const std::string u = f.key("MM") ? "mm" : f.key("CM") ? "cm" : f.key("Metres") ? "m" : f.key("Feet") ? "ft" : f.key("Inches") ? "in" : "";
      if (!u.empty()) code += " " + u + (sq ? "2" : "") + ":2";
      code += ">%";
    }
  }
  auto* m = dynamic_cast<MemDb*>(&s.db);
  if (!m) co_return;
  if (measures(code)) {
    if (code.find("%<Scale") != std::string::npos) {
      Id only = 0;
      int n = 0;
      for (Id i : s.db.order()) if (s.db.get(i)->type == EType::Viewport) only = i, ++n;
      if (!n) throw Fail("There is no viewport here. Go to a sheet first.");
      while (n > 1 || !only) {
        Reply r = co_await s.askEntity("Select viewport");
        if (r.kind == Reply::Enter) co_return;
        if (r.id && s.db.get(r.id)->type == EType::Viewport) { only = r.id; break; }
        s.print("That is not a viewport. Pick its edge.");
      }
      from = {only};
    } else {
      from = co_await s.select("Select objects to measure");
      if (from.empty()) co_return;
    }
  }
  Entity e;
  e.type = EType::Text;
  e.sources = from;
  e.space = m->space;
  e.attach = 0;
  e.style = s.tables().textStyle;
  if (auto* st = s.tables().textStyleDef(e.style)) e.widthFactor = st->widthFactor;
  const std::string words = workOut(code, *m, e);
  s.print("It says: " + words);
  double h = s.tables().textHeight;
  Reply p;
  for (;;) {
    std::vector<std::string> keys{"Height"};
    const double rot = s.tables().ucs.angle;
    p = co_await s.askPoint("Specify start point of text", keys, {}, [words, h, rot](P2 c, Ents& out) { out.push_back(makeText(c, words, h, rot)); });
    if (!p.key("Height")) break;
    Reply k = co_await s.askDistance("Specify height", {}, {}, s.len(h));
    if (k.kind == Reply::Number && k.n > 0) {
      h = k.n;
      Tables t = s.tables();
      t.textHeight = h;
      s.db.setTables(t);
    }
  }
  if (p.kind != Reply::Point) co_return;
  Entity x = makeText(p.p, code, h, s.tables().ucs.angle);
  x.sources = from;
  x.attach = 0;
  x.style = e.style;
  x.widthFactor = e.widthFactor;
  s.add(x);
}
Task<> cmdUpdateField(Session& s) {
  auto ids = co_await s.select();
  auto* m = dynamic_cast<MemDb*>(&s.db);
  int n = 0, changed = 0;
  if (m) for (Id i : ids) {
    Entity e = *s.db.get(i);
    if (!e.fielded()) continue;
    ++n;
    if (refreshFields(e, *m)) s.db.set(i, e), ++changed;
  }
  s.print(std::to_string(n) + " field(s) found, " + std::to_string(changed) + " updated.");
}
}  // namespace
void registerFields(Commands& c) {
  c.add({"FIELD", {}, "Annotate", "A text that keeps itself right: an area, a date, the sheet's name", [](Session& s) -> Task<> { s.ui({"field", "", {}}); co_return; }, false, false});
  c.add({"-FIELD", {}, "Annotate", "The same, asked on the command line", cmdField});
  c.add({"UPDATEFIELD", {}, "Annotate", "Work out fields again", cmdUpdateField});
}

}  // namespace ak::draft
