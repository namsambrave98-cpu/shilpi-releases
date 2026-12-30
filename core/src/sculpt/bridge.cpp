#include <akriti/sculpt/bridge.hpp>

#include "internal.hpp"

#include <charconv>

namespace ak::sculpt {

TriMesh fromMesh(const Mesh& m, const Vec3& origin, std::vector<int>* pointOf, std::vector<int>* faceOf) {
  TriMesh s;
  const mesh::Topology topo(m);
  s.v.reserve(std::size_t(topo.count()));
  for (int i : topo.first) {
    const Vec3 p = m.v[std::size_t(i)] - origin;
    s.v.push_back({float(p.x), float(p.y), float(p.z)});
  }
  s.t.reserve(m.f.size() * 2);
  bool anyQuad = false;
  std::vector<int> mate;
  if (faceOf) faceOf->clear();
  auto note = [&](int face) {
    if (faceOf) faceOf->resize(s.t.size(), face);
  };
  for (std::size_t at = 0; at < m.f.size(); ++at) {
    const auto& f = m.f[at];
    const int a = topo.at[std::size_t(f.a)], b = topo.at[std::size_t(f.b)], c = topo.at[std::size_t(f.c)], d = topo.at[std::size_t(f.d)];
    auto whole = [](int x, int y, int z) { return x != y && y != z && z != x; };
    if (!f.quad() || a == c || b == d) {
      if (whole(a, b, c)) s.t.push_back({a, b, c}), mate.push_back(-1);
      if (f.quad() && whole(a, c, d)) s.t.push_back({a, c, d}), mate.push_back(-1);
      note(int(at));
      continue;
    }
    // Along the shorter diagonal.
    const bool ac = (s.v[std::size_t(a)] - s.v[std::size_t(c)]).length2() <= (s.v[std::size_t(b)] - s.v[std::size_t(d)]).length2();
    const Tri x = ac ? Tri{a, b, c} : Tri{b, c, d}, y = ac ? Tri{a, c, d} : Tri{b, d, a};
    const bool both = whole(x[0], x[1], x[2]) && whole(y[0], y[1], y[2]);
    const int first = int(s.t.size());
    if (whole(x[0], x[1], x[2])) s.t.push_back(x), mate.push_back(both ? first + 1 : -1);
    if (whole(y[0], y[1], y[2])) s.t.push_back(y), mate.push_back(both ? first : -1);
    anyQuad = anyQuad || both;
    note(int(at));
  }
  if (anyQuad) s.mate = std::move(mate);
  if (pointOf) *pointOf = topo.at;
  return s;
}

Mesh toMesh(const TriMesh& s, const Vec3& origin, std::vector<int>* triOf) {
  if (triOf) triOf->clear();
  Mesh m;
  m.v.reserve(s.v.size());
  for (const V3& p : s.v) m.v.push_back(origin + Vec3{p.x, p.y, p.z});
  m.f.reserve(s.t.size());
  for (std::size_t i = 0; i < s.t.size(); ++i) {
    const Tri& f = s.t[i];
    const int g = i < s.mate.size() ? s.mate[i] : -1;
    if (g >= 0 && std::size_t(g) < s.t.size()) {
      if (std::size_t(g) < i) continue;
      const Tri& o = s.t[std::size_t(g)];
      // The side of f that the two share: the quad goes round through the other face's far point.
      bool done = false;
      for (int k = 0; k < 3 && !done; ++k) {
        const int a = f[k], b = f[(k + 1) % 3], c = f[(k + 2) % 3];
        if (runs(o, b, a)) m.f.push_back({a, third(o, a, b), b, c}), done = true;
      }
      if (done && triOf) triOf->push_back(int(i));
      if (done) continue;
    }
    m.f.push_back({f[0], f[1], f[2]});
    if (triOf) triOf->push_back(int(i));
  }
  return m;
}

Mesh moved(const Mesh& original, const TriMesh& before, const std::vector<V3>& now, const std::vector<int>& pointOf, const Vec3& origin) {
  Mesh m = original;
  for (std::size_t i = 0; i < m.v.size() && i < pointOf.size(); ++i) {
    const std::size_t p = std::size_t(pointOf[i]);
    if (p >= now.size() || p >= before.v.size() || now[p] == before.v[p]) continue;  // keep the exact numbers
    m.v[i] = origin + Vec3{now[p].x, now[p].y, now[p].z};
  }
  m.n.clear();
  return m;
}

namespace {
// Tells one mesh's faces from another's, whatever its points have moved to.
std::uint64_t faceMark(const Mesh& m) {
  std::uint64_t h = 1469598103934665603ull;
  for (const auto& f : m.f)
    for (int k = 0; k < 4; ++k) h = (h ^ std::uint64_t(std::uint32_t(f[k]))) * 1099511628211ull;
  return h;
}
void put(std::string& to, std::uint64_t n) {
  char b[24];
  to.append(b, std::to_chars(b, b + sizeof b, n, 36).ptr);
}
}  // namespace

// "1 <faces> <mark> <groups>;<runs>": a run is a group and how many faces on end have it, in base 36, as
// g.n with commas between; .n is left out for one face. Names follow as " g=name" with % for odd letters.
std::string writeGroups(const Mesh& m, const std::vector<std::uint16_t>& ofFace, const std::map<int, std::string>& names) {
  if (ofFace.size() != m.f.size() || std::all_of(ofFace.begin(), ofFace.end(), [](std::uint16_t g) { return g == 0; })) return {};
  std::string s = "1 ";
  put(s, m.f.size()), s += ' ', put(s, faceMark(m)), s += ' ';
  for (std::size_t i = 0; i < ofFace.size();) {
    std::size_t j = i;
    while (j < ofFace.size() && ofFace[j] == ofFace[i]) ++j;
    if (i) s += ',';
    put(s, ofFace[i]);
    if (j - i > 1) s += '.', put(s, j - i);
    i = j;
  }
  for (auto& [g, name] : names) {
    if (name.empty()) continue;
    s += ' ', put(s, std::uint64_t(g)), s += '=';
    for (unsigned char c : name) {
      static const char* hex = "0123456789abcdef";
      if (c <= ' ' || c == '%') s += '%', s += hex[c >> 4], s += hex[c & 15];
      else s += char(c);
    }
  }
  if (s.size() > kMostGroupsText) s.clear();
  return s;
}

Mesh toMesh(const TriMesh& s, const Vec3& origin, const std::map<int, std::string>& names, std::string& groups) {
  std::vector<int> triOf;
  Mesh m = toMesh(s, origin, &triOf);
  std::vector<std::uint16_t> ofFace;
  ofFace.reserve(triOf.size());
  for (int f : triOf) ofFace.push_back(std::uint16_t(s.groupAt(std::size_t(f))));
  groups = writeGroups(m, ofFace, names);
  return m;
}

bool readGroups(const std::string& text, const Mesh& m, std::vector<std::uint16_t>& ofFace, std::map<int, std::string>& names) {
  const char *p = text.data(), *end = p + text.size();
  auto number = [&](std::uint64_t& n) {
    const auto r = std::from_chars(p, end, n, 36);
    if (r.ec != std::errc()) return false;
    p = r.ptr;
    return true;
  };
  auto sign = [&](char c) { return p < end && *p == c && ++p; };
  std::uint64_t version = 0, faces = 0, mark = 0;
  if (!number(version) || version != 1 || !sign(' ') || !number(faces) || faces != m.f.size() || !sign(' ') || !number(mark) || !sign(' ') || mark != faceMark(m)) return false;
  std::vector<std::uint16_t> out;
  out.reserve(m.f.size());
  do {
    std::uint64_t g = 0, n = 1;
    if (!number(g) || g > 65535 || (sign('.') && !number(n)) || n > faces - out.size()) return false;
    out.insert(out.end(), std::size_t(n), std::uint16_t(g));
  } while (sign(','));
  if (out.size() != faces) return false;
  names.clear();
  while (sign(' ')) {
    std::uint64_t g = 0;
    if (!number(g) || g > 65535 || !sign('=')) break;
    std::string& name = names[int(g)];
    while (p < end && *p != ' ') {
      unsigned c = static_cast<unsigned char>(*p++);
      if (c == '%' && end - p >= 2) p = std::from_chars(p, p + 2, c, 16).ptr;
      name += char(c);
    }
  }
  ofFace = std::move(out);
  return true;
}

}  // namespace ak::sculpt
