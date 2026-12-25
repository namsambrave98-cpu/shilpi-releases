// What a drafter looks over before a drawing goes to a machine or to somebody else: outlines, gaps, leftovers.
// And typed command lines, answered as the person would see them.
// Which questions are worth answering, and that outlines are found from loose lines, follows CADCraft's command line
// (query, shapes, loops, usage), Copyright (c) 2026 ArtCraft Team and the CADCraft contributors, MIT or Apache-2.0.
#include "toolbox_impl.hpp"

#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace ak::ai::detail {

using namespace ak::draft;
using draft::Entity;
using draft::Id;

namespace {
MemDb& database(Host& h) {
  auto* d = h.drawing();
  if (!d) throw ToolError("No 2D drawing is open");
  return *d;
}
double tidy2(double v) { return round6(v); }
json pt2(P2 p) { return json::array({tidy2(p.x), tidy2(p.y)}); }
std::string name(Id id) { return "d" + std::to_string(id); }

std::vector<Id> idsOf(const MemDb& db, const json& l) {
  std::vector<Id> out;
  if (!l.is_array()) throw ToolError("a list of 2D objects is wanted");
  for (auto& x : l) {
    const std::string s = x.is_string() ? x.get<std::string>() : x.is_object() && x.contains("$o") ? x["$o"].get<std::string>() : "";
    const Id id = s.size() > 1 && s[0] == 'd' ? std::strtoull(s.c_str() + 1, nullptr, 10) : 0;
    if (!id || !db.get(id)) throw ToolError("There is no 2D object " + ak::ai::plainText(x.dump(), 40));
    out.push_back(id);
  }
  return out;
}
bool closedShape(const Entity& e) {
  return e.closed || e.type == EType::Circle || (e.type == EType::Ellipse && std::fabs(e.a1 - e.a0) > 2 * kPi - 1e-9);
}
double signedOf(const std::vector<P2>& p) {
  double a = 0;
  for (std::size_t i = 0; i < p.size(); ++i) a += p[i].cross(p[(i + 1) % p.size()]);
  return a / 2;
}

// Where an outline crosses itself, at most `most` places.
std::vector<P2> crossings(const std::vector<P2>& p, bool closed, std::size_t most) {
  struct Side { P2 a, b; std::size_t i; double lo, hi; };
  std::vector<Side> s;
  const std::size_t n = p.size(), sides = closed ? n : n - 1;
  double size = 0;
  for (std::size_t i = 0; i < sides; ++i) {
    const P2 a = p[i], b = p[(i + 1) % n];
    if (dist(a, b) > 0) s.push_back({a, b, i, std::min(a.x, b.x), std::max(a.x, b.x)});
    size = std::max(size, dist(p[0], a));
  }
  std::sort(s.begin(), s.end(), [](auto& a, auto& b) { return a.lo < b.lo; });
  std::vector<P2> out;
  for (std::size_t i = 0; i < s.size() && out.size() < most; ++i)
    for (std::size_t k = i + 1; k < s.size() && s[k].lo <= s[i].hi && out.size() < most; ++k) {
      const std::size_t d = s[i].i > s[k].i ? s[i].i - s[k].i : s[k].i - s[i].i;
      if (d <= 1 || (closed && d + 1 >= sides)) continue;
      const P2 u = s[i].b - s[i].a, v = s[k].b - s[k].a, w = s[k].a - s[i].a;
      const double c = u.cross(v);
      if (std::fabs(c) < 1e-14 * (u.len() * v.len() + 1e-300)) continue;
      const double t = w.cross(v) / c, q = w.cross(u) / c;
      if (t < -1e-9 || t > 1 + 1e-9 || q < -1e-9 || q > 1 + 1e-9) continue;
      const P2 at = s[i].a + u * t;
      if (std::none_of(out.begin(), out.end(), [&](P2 o) { return dist(o, at) <= size * 1e-9 + 1e-9; })) out.push_back(at);
    }
  return out;
}
}  // namespace

// One line for each curve: whether it closes, its size, and what a cutting machine would stumble over.
json draftShapes(Host& h, const json& list) {
  auto& db = database(h);
  json out = json::array();
  for (Id id : idsOf(db, list)) {
    const Entity& e = *db.get(id);
    if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) continue;
    const Box2 b = db.box(id);
    const double size = b.valid() ? (b.hi - b.lo).len() : 1;
    json j{{"object", name(id)}, {"kind", e.type == EType::Polyline ? "POLYLINE" : typeName(e.type)}, {"layer", ak::ai::plainText(e.props.layer)}, {"closed", closedShape(e)}, {"length", tidy2(length(e))}};
    auto p = flatten(e, std::max(size, 1e-9) * 1e-5);
    if (closedShape(e) && p.size() > 1 && dist(p.front(), p.back()) <= size * 1e-9) p.pop_back();
    if (closedShape(e)) j["area"] = tidy2(std::fabs(area(e))), j["clockwise"] = signedOf(p) < 0;
    else if (p.size() > 1) j["gap"] = tidy2(dist(p.front(), p.back()));
    if (e.type == EType::Polyline) {
      j["corners"] = e.v.size();
      json twice = json::array();
      for (std::size_t i = 0; i < e.v.size() && twice.size() < 10; ++i) {
        const bool last = i + 1 == e.v.size();
        if (last && (!e.closed || e.v.size() < 3)) break;
        if (dist(e.v[i].p, e.v[last ? 0 : i + 1].p) <= size * 1e-9) twice.push_back(pt2(e.v[i].p));
      }
      if (!twice.empty()) j["double_points"] = twice;
    }
    if ((e.type == EType::Polyline || e.type == EType::Spline) && p.size() > 3) {
      json x = json::array();
      for (P2 q : crossings(p, closedShape(e), 10)) x.push_back(pt2(q));
      if (!x.empty()) j["crosses_itself"] = x;
    }
    out.push_back(std::move(j));
  }
  return out;
}

// Loose lines and arcs put end to end: which make closed outlines, and where the others stop short.
json draftLoops(Host& h, const json& list, const json& o) {
  auto& db = database(h);
  struct Piece { Id id; Entity e; int a = -1, b = -1; bool used = false; };
  std::vector<Piece> pieces;
  json loops = json::array(), open = json::array(), branches = json::array();
  Box2 all;
  auto report = [&](const std::vector<Id>& ids, double round, double area, json& into) {
    json l = json::array();
    for (Id i : ids) l.push_back(name(i));
    json j{{"objects", l}, {"length", tidy2(round)}};
    if (area >= 0) j["area"] = tidy2(area);
    into.push_back(std::move(j));
  };
  for (Id id : idsOf(db, list)) {
    const Entity& e = *db.get(id);
    if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) continue;
    if (closedShape(e)) { report({id}, length(e), std::fabs(area(e)), loops); continue; }
    if (length(e) <= 0) continue;
    all.add(db.box(id));
    pieces.push_back({id, e});
  }
  const double size = all.valid() ? (all.hi - all.lo).len() : 1, tol = number(o, "gap", std::max(size * 1e-7, 1e-9), 0, 1e12);
  // Ends that meet share a place.
  std::vector<P2> at;
  std::vector<std::vector<int>> of;
  std::map<std::pair<long long, long long>, std::vector<int>> grid;
  const double cell = std::max(tol, size * 1e-6 + 1e-12) * 2;
  auto place = [&](P2 p, int piece) {
    const long long x = (long long)std::floor(p.x / cell), y = (long long)std::floor(p.y / cell);
    int best = -1;
    for (long long i = -1; i <= 1; ++i) for (long long k = -1; k <= 1; ++k)
      if (auto g = grid.find({x + i, y + k}); g != grid.end())
        for (int n : g->second) if (dist(at[std::size_t(n)], p) <= tol && (best < 0 || dist(at[std::size_t(n)], p) < dist(at[std::size_t(best)], p))) best = n;
    if (best < 0) best = int(at.size()), at.push_back(p), of.emplace_back(), grid[{x, y}].push_back(best);
    of[std::size_t(best)].push_back(piece);
    return best;
  };
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    const Range r = range(pieces[i].e);
    pieces[i].a = place(pointAt(pieces[i].e, r.lo), int(i));
    pieces[i].b = place(pointAt(pieces[i].e, r.hi), int(i));
  }
  for (std::size_t n = 0; n < at.size(); ++n) if (of[n].size() > 2 && branches.size() < 100) branches.push_back({{"at", pt2(at[n])}, {"objects", of[n].size()}});
  struct End { P2 p; Id id; std::size_t chain; };
  std::vector<End> ends;
  auto walk = [&](std::size_t from, int start) {
    std::vector<Id> ids;
    std::vector<P2> line;
    double round = 0;
    int here = start;
    std::size_t i = from;
    for (;;) {
      Piece& q = pieces[i];
      q.used = true;
      ids.push_back(q.id);
      round += length(q.e);
      const Box2 b = db.box(q.id);
      auto p = flatten(q.e, std::max((b.hi - b.lo).len(), 1e-9) * 1e-5);
      if (q.a != here) std::reverse(p.begin(), p.end());
      line.insert(line.end(), p.begin(), p.end());
      here = q.a == here ? q.b : q.a;
      if (here == start || of[std::size_t(here)].size() != 2) break;
      const int next = pieces[std::size_t(of[std::size_t(here)][0])].used ? of[std::size_t(here)][1] : of[std::size_t(here)][0];
      if (pieces[std::size_t(next)].used) break;
      i = std::size_t(next);
    }
    if (here == start) { report(ids, round, std::fabs(signedOf(line)), loops); return; }
    report(ids, round, -1, open);
    open.back()["ends"] = json::array({pt2(at[std::size_t(start)]), pt2(at[std::size_t(here)])});
    if (of[std::size_t(start)].size() == 1) ends.push_back({at[std::size_t(start)], ids.front(), open.size() - 1});
    if (of[std::size_t(here)].size() == 1) ends.push_back({at[std::size_t(here)], ids.back(), open.size() - 1});
  };
  // Chains that end somewhere first, then what goes round.
  for (std::size_t i = 0; i < pieces.size(); ++i)
    for (int n : {pieces[i].a, pieces[i].b}) if (!pieces[i].used && of[std::size_t(n)].size() != 2) walk(i, n);
  for (std::size_t i = 0; i < pieces.size(); ++i) if (!pieces[i].used) walk(i, pieces[i].a);
  // The nearest other loose end: most often a gap somebody meant to close.
  json gaps = json::array();
  std::sort(ends.begin(), ends.end(), [](auto& a, auto& b) { return a.p.x < b.p.x; });
  std::vector<std::tuple<double, std::size_t, std::size_t>> near;
  for (std::size_t i = 0; i < ends.size(); ++i) {
    double best = size * 0.05;
    std::size_t to = i;
    for (int way : {-1, 1})
      for (long long k = (long long)i + way; k >= 0 && k < (long long)ends.size() && std::fabs(ends[std::size_t(k)].p.x - ends[i].p.x) <= best; k += way)
        if (const double d = dist(ends[std::size_t(k)].p, ends[i].p); d < best) best = d, to = std::size_t(k);
    if (to != i) near.emplace_back(best, std::min(i, to), std::max(i, to));
  }
  std::sort(near.begin(), near.end());
  near.erase(std::unique(near.begin(), near.end()), near.end());
  for (auto& [d, i, k] : near) if (gaps.size() < 100) gaps.push_back({{"gap", tidy2(d)}, {"from", pt2(ends[i].p)}, {"to", pt2(ends[k].p)}, {"objects", json::array({name(ends[i].id), name(ends[k].id)})}});
  return {{"closed", loops}, {"open", open}, {"gaps", gaps}, {"branches", branches}};
}

json draftUnused(Host& h) {
  auto& db = database(h);
  Tables t = db.tables();
  json j = json::object();
  for (auto& [what, n] : dropUnused(t, db)) if (n.empty() || n[0] != '*')   // pictures of dimensions come and go by themselves
    j[what == "linetype" ? "linetypes" : what == "dimension style" ? "dimension_styles" : what == "text style" ? "text_styles" : what + "s"].push_back(ak::ai::plainText(n, 80));
  return j;
}

// Command lines as they are typed: a space or a new line is Enter, except inside a text. A line that starts with a command
// ends the one before it, so that nobody has to count empty lines. What comes back reads like the command window: each
// question with what was answered.
DraftRun draftType(Host& h, const std::string& line) {
  auto* sp = h.drafting();
  if (!sp) throw ToolError("No 2D drawing is open");
  auto& s = *sp;
  auto& db = database(h);
  if (s.busy()) s.escape();
  s.selection.clear();
  s.relativeInput = false;
  Box2 all;
  for (Id id : db.order()) all.add(db.box(id));
  s.pickRadius = all.valid() ? std::max(1e-6, (all.hi - all.lo).len() * 1e-4) : 1e-6;
  DraftRun out;
  auto say = [&](const std::string& m) { if (out.said.size() < 8000) out.said += (out.said.empty() ? "" : "\n") + m; };
  struct Listen {
    draft::Session& s;
    std::function<void(const std::string&)> was;
    ~Listen() { s.setPrinter(std::move(was)); if (s.busy()) s.escape(); }
  } listen{s, s.setPrinter(say)};
  auto stop = [&](const std::string& why) { throw ToolError(why + (out.said.empty() ? "" : "\n" + out.said)); };
  std::string running;
  auto finish = [&] {
    if (running.empty() || s.busy()) return;
    for (Id id : s.created) if (db.get(id) && std::find(out.made.begin(), out.made.end(), id) == out.made.end()) out.made.push_back(id);
    if (!s.trouble.empty()) stop(running + ": " + s.trouble);
    running.clear();
  };
  auto send = [&](const std::string& t) {
    if (!s.busy()) {
      if (t.empty()) return;
      auto* c = draft::Commands::instance().find(t);
      if (!c) stop("No 2D command is called " + ak::ai::plainText(t, 40));
      if (auto why = draftRefused(*c); !why.empty()) stop(why);
      running = c->name;
      say("> " + c->name);
      s.created.clear();
      if (!s.start(c->name)) stop(c->name + " could not be started");
    } else {
      if (!t.empty() && (t[0] == '(' || t[0] == '!') && !s.wantsText()) stop("Routines cannot be typed here");
      const std::string was = s.prompt();
      say(was + " " + t);
      const std::size_t before = out.said.size();
      s.text(t);
      if (s.busy() && s.prompt() == was && out.said.size() > before && !t.empty()) {
        const std::string told = out.said.substr(before);
        for (const char* w : {"Requires", "Point or option", "Invalid", "Select an object or", "cannot be the answer"})
          if (told.find(w) != std::string::npos) stop(running + ": \"" + ak::ai::plainText(t, 60) + "\" was not accepted");
      }
    }
    auto r = std::move(s.requests);
    s.requests.clear();
    for (auto& q : r) {
      if (q.what == "space") draftSpace(h, q.arg);
      else if (q.what.rfind("zoom", 0) == 0 || q.what == "pan" || q.what == "regen" || q.what == "plan" || q.what == "viewgo" || q.what == "lookat" || q.what == "saveprefs" ||
               q.what == "learnt" || q.what == "viewsave" || q.what == "rules" || q.what == "toggle") s.requests.push_back(q);
      else s.requests.clear(), stop(running + ": this way of using it opens a window");
    }
    finish();
  };
  std::string tok;
  for (std::size_t i = 0; i <= line.size(); ++i) {
    const char c = i < line.size() ? line[i] : '\n';
    if (c == '\r') continue;
    const bool end = c == ';' || c == '\n';
    if (end) {
      if (!tok.empty()) {
        const bool words = s.busy() && s.wantsText();
        send(std::exchange(tok, ""));
        if (c == ';' && !words && s.busy()) send("");
      } else if (s.busy() && i < line.size()) send("");
      if (c == '\n' && s.busy() && !s.wantsText() && i + 1 < line.size()) {
        const std::string next = line.substr(i + 1, line.find_first_of(" ;\n\r", i + 1) - i - 1);
        if (next.size() > 1 && next.find_first_of("0123456789,<@") == std::string::npos && draft::Commands::instance().find(next)) for (int k = 0; s.busy() && k < 12; ++k) send("");
      }
    } else if (c == ' ' && !(s.busy() && s.wantsText())) { if (!tok.empty()) send(std::exchange(tok, "")); }
    else tok += c;
  }
  // At the end of the line, Enter ends commands that go on asking.
  for (int i = 0; s.busy() && i < 12; ++i) send("");
  if (s.busy()) stop(running + " still needs an answer. It asks: " + s.prompt());
  s.selection.clear();
  return out;
}

}  // namespace ak::ai::detail
