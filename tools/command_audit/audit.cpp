#include "audit.hpp"
#include "probe.hpp"

#include <map>
#include <set>
#include <sstream>

using namespace audit;

namespace {
int gRun = 0, gFail = 0;
std::string gOnly;

std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> out;
  std::string w;
  std::istringstream in(s);
  while (std::getline(in, w, by)) out.push_back(w);
  return out;
}
// $2.f(x,y,z) / $2.e(x,y,z): the face or edge of object 2 nearest that point, as a pick would find it.
std::string parts(std::string s, const std::vector<ObjectId>& ids, const Document& d) {
  for (std::size_t p = 0; (p = s.find('$', p)) != std::string::npos; ++p) {
    std::size_t q = p + 1;
    while (q < s.size() && isdigit((unsigned char)s[q])) ++q;
    if (q == p + 1 || s.compare(q, 1, ".") || (s[q + 1] != 'f' && s[q + 1] != 'e') || s.compare(q + 2, 1, "(")) continue;
    const std::size_t close = s.find(')', q);
    const ObjectId id = ids.at(std::stoul(s.substr(p + 1, q - p - 1)) - 1);
    auto c = split(s.substr(q + 3, close - q - 3), ',');
    const bool face = s[q + 1] == 'f';
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(d.get(id)->shape, face ? TopAbs_FACE : TopAbs_EDGE, all);
    const TopoDS_Shape at = geom::point({std::stod(c[0]), std::stod(c[1]), std::stod(c[2])}).shape;
    int best = 0;
    double dist = 1e300;
    for (int i = 1; i <= all.Extent(); ++i)
      if (double x = geom::distance(all(i), at); x < dist) dist = x, best = i;
    s.replace(p, close - p + 1, ref(id) + (face ? ".f" : ".e") + std::to_string(best));
  }
  return s;
}
std::string fill(std::string s, const std::vector<ObjectId>& ids) {
  std::string all;
  for (auto i : ids) all += ref(i) + " ";
  all += "enter";
  for (auto p = s.find("$*"); p != std::string::npos; p = s.find("$*")) s.replace(p, 2, all);
  for (auto p = s.find("$L"); p != std::string::npos; p = s.find("$L")) s.replace(p, 2, ids.empty() ? "#0" : ref(ids.back()));
  for (std::size_t k = ids.size(); k >= 1; --k) {
    std::string var = "$" + std::to_string(k);
    for (auto p = s.find(var); p != std::string::npos; p = s.find(var)) s.replace(p, var.size(), ref(ids[k - 1]));
  }
  return s;
}
double curveLength(const TopoDS_Shape& s) { return geom::length(s); }
bool close(double got, double want) { return std::abs(got - want) <= std::max(1e-3, 1e-3 * std::abs(want)); }
}  // namespace

void report(const char* command, const std::string& what, const std::string& wrong) {
  if (!gOnly.empty() && ("," + gOnly + ",").find("," + std::string(command) + ",") == std::string::npos) return;
  ++gRun;
  if (wrong.empty()) printf("ok   %-22s %s\n", command, what.c_str());
  else ++gFail, printf("FAIL %-22s %s\n     line : %s\n", command, wrong.c_str(), what.c_str());
  fflush(stdout);
}

void C(const char* command, const std::string& setup, const std::string& line, const std::string& expect) {
  if (!gOnly.empty() && ("," + gOnly + ",").find("," + std::string(command) + ",") == std::string::npos) return;
  ++gRun;
  Document d;
  std::string printed, bad;
  auto say = [&](const std::string& m) { printed += m + "\n"; };
  bool wantErr = (" " + expect + " ").find(" err ") != std::string::npos;
  try {
    for (auto& l : split(setup, ';')) {
      if (l.find_first_not_of(' ') == std::string::npos) continue;
      d.clearSelection();
      CommandSession::runLine(d, fill(parts(l, d.objectIds(), d), d.objectIds()), Plane::worldXY(), say);
    }
  } catch (const std::exception& e) {
    bad = std::string("setup: ") + e.what();
  } catch (const Standard_Failure& e) {
    bad = std::string("setup: ") + e.GetMessageString();
  }
  const std::vector<ObjectId> before = d.objectIds();
  std::map<ObjectId, std::uint64_t> rev;
  for (auto id : before) rev[id] = d.get(id)->revision;
  printed.clear();
  if (bad.empty()) {
    d.clearSelection();
    try {
      if (getenv("AUDIT_SHOW")) {
        for (auto id : before) printf("     before #%llu %s\n", (unsigned long long)id, geom::describe(d.get(id)->shape).c_str());
        printf("     -> %s\n", fill(parts(line, before, d), before).c_str());
      }
      CommandSession::runLine(d, fill(parts(line, before, d), before), Plane::worldXY(), say);
      if (wantErr) bad = "should have refused";
    } catch (const std::exception& e) {
      if (!wantErr) bad = e.what();
    } catch (const Standard_Failure& e) {
      if (!wantErr) bad = std::string("kernel: ") + e.GetMessageString();
    }
  }
  if (bad.empty()) {
    std::vector<ObjectId> made, changed;
    for (auto id : d.objectIds()) {
      auto it = rev.find(id);
      if (it == rev.end()) made.push_back(id), changed.push_back(id);
      else if (it->second != d.get(id)->revision) changed.push_back(id);
    }
    BBox box;
    double v = 0, a = 0, l = 0;
    int faces = 0, edges = 0;
    for (auto id : changed) {
      auto o = d.get(id);
      if (getenv("AUDIT_SHOW")) printf("     #%llu a=%g v=%g %s\n", (unsigned long long)id, geom::area(o->shape), geom::volume(o->shape), geom::describe(o->shape).c_str());
      const TopoDS_Shape& s = o->shape;
      if (s.IsNull()) continue;
      box.add(geom::boundingBox(s, true));
      v += std::abs(geom::volume(s));
      a += geom::area(s);
      l += curveLength(s);
      faces += count(s, TopAbs_FACE);
      edges += count(s, TopAbs_EDGE);
      if (!geom::isValid(s)) bad += " [#" + std::to_string(id) + " is not valid geometry]";
      const double diag = geom::boundingBox(s, true).diagonal(), out = stray(s);
      if (!o->annotation && out > 0.02 * diag + 0.01) bad += " [picture strays " + std::to_string(out) + " mm]";
    }
    for (auto& word : split(expect, ' ')) {
      if (word.empty() || word == "err") continue;
      const auto eq = word.find_first_of("=~");
      const std::string key = word.substr(0, eq), val = eq == std::string::npos ? "" : word.substr(eq + 1);
      auto num = [&] { return std::stod(val); };
      auto miss = [&](const std::string& got) { bad += " [" + word + " got " + got + "]"; };
      if (key == "n" && int(made.size()) != int(num())) miss(std::to_string(made.size()));
      else if (key == "N" && int(d.objectIds().size()) != int(num())) miss(std::to_string(d.objectIds().size()));
      else if (key == "v" && !close(v, num())) miss(std::to_string(v));
      else if (key == "a" && !close(a, num())) miss(std::to_string(a));
      else if (key == "l" && !close(l, num())) miss(std::to_string(l));
      else if (key == "faces" && faces != int(num())) miss(std::to_string(faces));
      else if (key == "edges" && edges != int(num())) miss(std::to_string(edges));
      else if (key == "kind") {
        if (changed.empty()) miss("nothing");
        for (auto id : changed)
          if (std::string k = geomKindName(d.get(id)->kind()); k.substr(0, val.size()) != val && !(val == "solid" && k == "closed solid")) { miss(k); break; }
      } else if (key == "box") {
        auto q = split(val, ',');
        const double w[6] = {std::stod(q[0]), std::stod(q[1]), std::stod(q[2]), std::stod(q[3]), std::stod(q[4]), std::stod(q[5])};
        const double g[6] = {box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z};
        const double tol = 0.01 + 1e-3 * std::sqrt((w[3] - w[0]) * (w[3] - w[0]) + (w[4] - w[1]) * (w[4] - w[1]) + (w[5] - w[2]) * (w[5] - w[2]));
        for (int i = 0; i < 6; ++i)
          if (std::abs(g[i] - w[i]) > tol) {
            char t[200];
            snprintf(t, sizeof t, "%.4g,%.4g,%.4g,%.4g,%.4g,%.4g", g[0], g[1], g[2], g[3], g[4], g[5]);
            miss(changed.empty() ? "nothing" : t);
            break;
          }
      } else if (key == "sel") {
        std::set<ObjectId> want, got(d.selection().begin(), d.selection().end());
        if (val != "none")
          for (auto& r : split(val, ',')) want.insert(std::stoull(fill(r, before).substr(1)));
        if (want != got) {
          std::string t;
          for (auto i : got) t += ref(i) + ",";
          miss(t.empty() ? "none" : t);
        }
      } else if (key == "gone") {
        if (d.get(std::stoull(fill(val, before).substr(1)))) miss("still there");
      } else if (key == "same") {
        const ObjectId id = std::stoull(fill(val, before).substr(1));
        if (!d.get(id) || d.get(id)->revision != rev[id]) miss("changed");
      } else if (key == "out") {
        std::string t = val;
        for (auto& c : t)
          if (c == '_') c = ' ';
        if (printed.find(t) == std::string::npos) miss("'" + printed.substr(0, 160) + "'");
      }
    }
    // AUDIT_REVIEW=1: what each case without a measured expectation made, for reading through.
    if (expect.empty() && getenv("AUDIT_REVIEW")) {
      printf("REVIEW %s | %s\n", command, line.c_str());
      std::string p = printed;
      for (auto& ch : p) if (ch == '\n') ch = '/';
      if (!p.empty()) printf("   said: %.150s\n", p.c_str());
      int shown = 0;
      for (auto id : changed) {
        auto o = d.get(id);
        if (shown++ == 3) { printf("   ... %zu changed\n", changed.size()); break; }
        if (o->shape.IsNull()) { printf("   #%llu %s (no shape)\n", (unsigned long long)id, geomKindName(o->kind())); continue; }
        const BBox b = geom::boundingBox(o->shape, true);
        printf("   %s#%llu %s a=%.4g v=%.4g box %.4g,%.4g,%.4g..%.4g,%.4g,%.4g\n", rev.count(id) ? "" : "new ", (unsigned long long)id,
               geomKindName(o->kind()), geom::area(o->shape), geom::volume(o->shape), b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z);
      }
      int gone = 0;
      for (auto id : before) if (!d.get(id)) ++gone;
      std::string sel;
      for (auto id : d.selection()) sel += ref(id);
      printf("   gone=%d sel=%s\n", gone, sel.substr(0, 60).c_str());
    }
    // Undo must bring back what was there.
    if (bad.empty() && !changed.empty() && d.canUndo() && std::string(command).find("Undo") == std::string::npos && std::string(command).rfind("Redo", 0) != 0) {
      d.undo();
      std::set<ObjectId> back;
      for (auto id : d.objectIds()) back.insert(id);
      if (back != std::set<ObjectId>(before.begin(), before.end())) bad += " [one undo does not bring the model back]";
    }
  }
  if (!bad.empty()) {
    ++gFail;
    printf("FAIL %-22s %s\n     setup: %s\n     line : %s\n", command, bad.c_str(), setup.c_str(), line.c_str());
  } else {
    printf("ok   %-22s %s\n", command, line.c_str());
  }
  fflush(stdout);
}

void transformCases();
void solidCases();
void surfaceCases();
void curveCases();
void draftingCases();
void selectCases();
void restCases();
void rest2Cases();
void analyzeCases();
void meshCases();
void fileCases();
int main(int argc, char** argv) {
  if (argc > 1) gOnly = argv[1];
  transformCases();
  solidCases();
  surfaceCases();
  curveCases();
  draftingCases();
  selectCases();
  restCases();
  rest2Cases();
  analyzeCases();
  meshCases();
  fileCases();
  printf("%d cases, %d failed\n", gRun, gFail);
  return gFail ? 1 : 0;
}
