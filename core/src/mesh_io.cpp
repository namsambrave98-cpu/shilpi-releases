#include "mesh_io.hpp"

#include <akriti/geometry.hpp>
#include <akriti/naming.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace ak::io::meshio {

using nlohmann::json;

namespace {

// Numbers go into the text as base64 of their bytes, lowest byte first on every machine we build for.
std::string pack(const void* data, std::size_t n) {
  static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const auto* p = static_cast<const std::uint8_t*>(data);
  std::string s;
  s.reserve(n * 4 / 3 + 4);
  for (std::size_t i = 0; i < n; i += 3) {
    const std::uint32_t v = (std::uint32_t(p[i]) << 16) | (i + 1 < n ? std::uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    s += k[v >> 18], s += k[(v >> 12) & 63], s += i + 1 < n ? k[(v >> 6) & 63] : '=', s += i + 2 < n ? k[v & 63] : '=';
  }
  return s;
}
std::vector<std::uint8_t> unpack(const std::string& s) {
  std::vector<std::uint8_t> out;
  out.reserve(s.size() * 3 / 4);
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (d < 0) continue;
    v = (v << 6) | std::uint32_t(d), bits += 6;
    if (bits >= 8) bits -= 8, out.push_back(std::uint8_t(v >> bits));
  }
  return out;
}
template <class T>
json store(const std::vector<T>& v) {
  return pack(v.data(), v.size() * sizeof(T));
}
template <class T>
std::vector<T> load(const json& j, const char* key) {
  if (!j.contains(key)) return {};
  const auto b = unpack(j[key].get<std::string>());
  std::vector<T> v(b.size() / sizeof(T));
  if (!v.empty()) std::memcpy(static_cast<void*>(v.data()), b.data(), v.size() * sizeof(T));
  return v;
}

std::string stem(const std::string& path) {
  std::string b = path.substr(path.find_last_of("/\\") + 1);
  return b.substr(0, b.find_last_of('.'));
}

void addMesh(Document& doc, ImportReport& rep, Mesh m, const std::string& name) {
  if (m.f.empty()) return;
  Object o;
  o.shape = mesh::toShape(std::move(m));
  o.name = name;
  o.layer = doc.state().currentLayer;
  o.names = nameFresh(o.shape, nextTag("mesh"));
  doc.add(std::move(o));
  rep.objects++;
}

// A polygon of any size as triangles and quads, kept together as an ngon.
void polygon(Mesh& m, const std::vector<int>& p) {
  if (p.size() < 3) return;
  if (p.size() <= 4) {
    m.f.push_back(p.size() == 3 ? Mesh::Face{p[0], p[1], p[2]} : Mesh::Face{p[0], p[1], p[2], p[3]});
    return;
  }
  Vec3 n{}, c = m.v[p[0]];
  for (std::size_t i = 0; i < p.size(); ++i) n += (m.v[p[i]] - c).cross(m.v[p[(i + 1) % p.size()]] - c);
  n = n.normalized();
  const Vec3 x = n.cross(std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized(), y = n.cross(x);
  std::vector<std::array<double, 2>> q;
  std::vector<int> ring;
  for (std::size_t i = 0; i < p.size(); ++i) q.push_back({(m.v[p[i]] - c).dot(x), (m.v[p[i]] - c).dot(y)}), ring.push_back(int(i));
  std::vector<int> g;
  for (auto& t : mesh::triangulate(q, {ring}))
    if (std::max({t[0], t[1], t[2]}) < int(p.size())) g.push_back(int(m.f.size())), m.f.push_back({p[t[0]], p[t[1]], p[t[2]]});
  if (g.size() > 1) m.ngons.push_back(g);
}

Mesh readStl(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("could not open " + path);
  std::string b((std::istreambuf_iterator<char>(in)), {});
  Mesh m;
  auto tri = [&](const Vec3* p) {
    const int k = int(m.v.size());
    for (int i = 0; i < 3; ++i) m.v.push_back(p[i]);
    m.f.push_back({k, k + 1, k + 2});
  };
  std::uint32_t n = 0;
  if (b.size() >= 84) std::memcpy(&n, b.data() + 80, 4);
  if (b.size() >= 84 && b.size() >= 84 + std::size_t(n) * 50 && (n > 0 || b.compare(0, 5, "solid") != 0) &&
      (b.compare(0, 5, "solid") != 0 || b.size() == 84 + std::size_t(n) * 50)) {
    for (std::uint32_t i = 0; i < n; ++i) {
      float f[9];
      std::memcpy(f, b.data() + 84 + std::size_t(i) * 50 + 12, 36);
      const Vec3 p[3] = {{f[0], f[1], f[2]}, {f[3], f[4], f[5]}, {f[6], f[7], f[8]}};
      tri(p);
    }
  } else {
    std::istringstream is(b);
    std::string w;
    Vec3 p[3];
    int k = 0;
    while (is >> w)
      if (w == "vertex" && is >> p[k].x >> p[k].y >> p[k].z && ++k == 3) tri(p), k = 0;
  }
  if (m.f.empty()) throw std::runtime_error("no triangles in " + path);
  return mesh::unwelded(mesh::welded(m, 180), 22.5);  // STL knows no shared points
}

struct Named {
  std::string name;
  Mesh m;
};

std::vector<Named> readObj(const std::string& path) {
  std::ifstream in(path);
  if (!in) throw std::runtime_error("could not open " + path);
  std::vector<Vec3> v, n;
  std::vector<std::array<double, 2>> t;
  std::vector<Named> out(1);
  std::map<std::array<int, 3>, int> seen;
  bool allT = true, allN = true;
  auto close = [&](const std::string& name) {
    if (!out.back().m.f.empty()) {
      if (!allT) out.back().m.uv.clear();
      if (!allN) out.back().m.n.clear();
      out.push_back({});
    }
    out.back().name = name;
    seen.clear(), allT = allN = true;
  };
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && line.back() == '\\') {
      line.pop_back();
      std::string more;
      if (!std::getline(in, more)) break;
      line += ' ' + more;
    }
    std::istringstream is(line);
    std::string w;
    if (!(is >> w)) continue;
    if (w == "v") {
      Vec3 p;
      is >> p.x >> p.y >> p.z;
      v.push_back(p);
    } else if (w == "vn") {
      Vec3 p;
      is >> p.x >> p.y >> p.z;
      n.push_back(p);
    } else if (w == "vt") {
      std::array<double, 2> p{};
      is >> p[0] >> p[1];
      t.push_back(p);
    } else if (w == "o" || w == "g") {
      std::string name;
      std::getline(is, name);
      name.erase(0, name.find_first_not_of(" \t"));
      while (!name.empty() && std::isspace((unsigned char)name.back())) name.pop_back();
      close(name == "default" ? "" : name);
    } else if (w == "f") {
      Mesh& m = out.back().m;
      std::vector<int> p;
      while (is >> w) {
        std::array<int, 3> k{0, 0, 0};
        std::size_t at = 0;
        for (int i = 0; i < 3 && at <= w.size(); ++i) {
          const std::size_t e = std::min(w.find('/', at), w.size());
          if (e > at) k[i] = std::atoi(w.substr(at, e - at).c_str());
          at = e + 1;
        }
        const int sizes[3] = {int(v.size()), int(t.size()), int(n.size())};
        for (int i = 0; i < 3; ++i) k[i] = k[i] > 0 ? k[i] - 1 : k[i] < 0 ? sizes[i] + k[i] : -1;
        if (k[0] < 0 || k[0] >= sizes[0]) throw std::runtime_error("a face in " + path + " points at a vertex that is not there");
        allT = allT && k[1] >= 0 && k[1] < sizes[1], allN = allN && k[2] >= 0 && k[2] < sizes[2];
        auto [it, fresh] = seen.emplace(k, int(m.v.size()));
        if (fresh) {
          m.v.push_back(v[k[0]]);
          m.uv.push_back(k[1] >= 0 && k[1] < sizes[1] ? t[k[1]] : std::array<double, 2>{});
          m.n.push_back(k[2] >= 0 && k[2] < sizes[2] ? n[k[2]] : Vec3{0, 0, 1});
        }
        p.push_back(it->second);
      }
      polygon(m, p);
    }
  }
  close("");
  if (out.back().m.f.empty()) out.pop_back();
  if (out.empty()) throw std::runtime_error("no faces in " + path);
  return out;
}

Mesh readPly(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("could not open " + path);
  std::string line, format;
  struct Prop {
    std::string name, type, count;
  };
  struct Element {
    std::string name;
    long n = 0;
    std::vector<Prop> p;
  };
  std::vector<Element> el;
  std::getline(in, line);
  if (line.compare(0, 3, "ply") != 0) throw std::runtime_error("not a PLY file: " + path);
  while (std::getline(in, line)) {
    std::istringstream is(line);
    std::string w;
    is >> w;
    if (w == "end_header") break;
    if (w == "format") is >> format;
    if (w == "element") {
      Element e;
      is >> e.name >> e.n;
      el.push_back(e);
    }
    if (w == "property" && !el.empty()) {
      Prop p;
      is >> p.type;
      if (p.type == "list") is >> p.count >> p.type;
      is >> p.name;
      el.back().p.push_back(p);
    }
  }
  if (format == "binary_big_endian") throw std::runtime_error("this kind of PLY (big-endian) cannot be read yet");
  const bool text = format == "ascii";
  auto value = [&](const std::string& t) -> double {
    if (text) {
      double d = 0;
      in >> d;
      return d;
    }
    auto raw = [&](auto x) {
      in.read(reinterpret_cast<char*>(&x), sizeof x);
      return double(x);
    };
    if (t == "float" || t == "float32") return raw(0.f);
    if (t == "double" || t == "float64") return raw(0.0);
    if (t == "uchar" || t == "uint8") return raw(std::uint8_t(0));
    if (t == "char" || t == "int8") return raw(std::int8_t(0));
    if (t == "ushort" || t == "uint16") return raw(std::uint16_t(0));
    if (t == "short" || t == "int16") return raw(std::int16_t(0));
    if (t == "uint" || t == "uint32") return raw(std::uint32_t(0));
    return raw(std::int32_t(0));
  };
  Mesh m;
  for (auto& e : el)
    for (long i = 0; i < e.n; ++i) {
      if (!in) throw std::runtime_error("the file ends too early: " + path);
      Vec3 p, n;
      Color c;
      bool hasN = false, hasC = false;
      for (auto& q : e.p) {
        if (!q.count.empty()) {
          const int k = int(value(q.count));
          std::vector<int> ids;
          for (int j = 0; j < k; ++j) ids.push_back(int(value(q.type)));
          if (e.name == "face" && (q.name == "vertex_indices" || q.name == "vertex_index")) {
            for (int x : ids)
              if (x < 0 || x >= int(m.v.size())) throw std::runtime_error("a face in " + path + " points at a vertex that is not there");
            polygon(m, ids);
          }
          continue;
        }
        const double d = value(q.type);
        if (q.name == "x") p.x = d;
        else if (q.name == "y") p.y = d;
        else if (q.name == "z") p.z = d;
        else if (q.name == "nx") n.x = d, hasN = true;
        else if (q.name == "ny") n.y = d;
        else if (q.name == "nz") n.z = d;
        else if (q.name == "red") c.r = std::uint8_t(d), hasC = true;
        else if (q.name == "green") c.g = std::uint8_t(d);
        else if (q.name == "blue") c.b = std::uint8_t(d);
      }
      if (e.name != "vertex") continue;
      m.v.push_back(p);
      if (hasN) m.n.push_back(n);
      if (hasC) m.color.push_back(c);
    }
  if (m.f.empty()) throw std::runtime_error("no faces in " + path);
  return m;
}

}  // namespace

json toJson(const Mesh& m) {
  json j;
  j["vertices"] = store(m.v), j["faces"] = store(m.f);
  if (!m.n.empty()) j["normals"] = store(m.n);
  if (!m.color.empty()) j["colors"] = store(m.color);
  if (!m.uv.empty()) j["uv"] = store(m.uv);
  if (!m.faceColor.empty()) j["faceColors"] = store(m.faceColor);
  if (!m.ngons.empty()) {
    std::vector<int> flat;
    for (auto& g : m.ngons) flat.push_back(int(g.size())), flat.insert(flat.end(), g.begin(), g.end());
    j["ngons"] = store(flat);
  }
  return j;
}

Mesh fromJson(const json& j) {
  Mesh m;
  m.v = load<Vec3>(j, "vertices"), m.f = load<Mesh::Face>(j, "faces"), m.n = load<Vec3>(j, "normals");
  m.color = load<Color>(j, "colors"), m.uv = load<std::array<double, 2>>(j, "uv"), m.faceColor = load<Color>(j, "faceColors");
  const auto flat = load<int>(j, "ngons");
  for (std::size_t i = 0; i < flat.size();) {
    const std::size_t n = std::size_t(std::max(0, flat[i++]));
    std::vector<int> g;
    for (std::size_t k = 0; k < n && i < flat.size(); ++k, ++i)
      if (flat[i] >= 0 && flat[i] < int(m.f.size())) g.push_back(flat[i]);
    m.ngons.push_back(g);
  }
  return m;
}

ImportReport importFile(Document& doc, const std::string& path, const std::string& ext) {
  ImportReport rep;
  std::vector<Named> all;
  if (ext == "stl") all.push_back({stem(path), readStl(path)});
  else if (ext == "ply") all.push_back({stem(path), readPly(path)});
  else all = readObj(path);
  Transaction tx(doc, "Import");
  rep.layers = 1;
  for (auto& n : all) addMesh(doc, rep, std::move(n.m), n.name);
  return rep;
}

void exportFile(const Document& doc, const std::string& path, const std::string& ext, const ExportOptions& opt) {
  std::vector<Named> all;
  for (auto& o : exportObjects(doc, opt)) {
    const auto k = o->kind();
    if (o->annotation || (k != GeomKind::Mesh && k != GeomKind::Surface && k != GeomKind::PolySurface && k != GeomKind::Solid)) continue;
    all.push_back({o->name.empty() ? "object_" + std::to_string(o->id) : o->name, mesh::fromShape(o->shape, opt.stlDeflection, 17, 0, false)});
  }
  if (all.empty()) throw std::runtime_error("nothing to export: a mesh file needs surfaces, solids or meshes");
  std::ofstream out(path, std::ios::binary);
  if (!out) throw std::runtime_error("could not write " + path);
  out.precision(12);
  if (ext == "stl") {
    char head[80] = AK_APP_NAME " STL, millimetres";
    out.write(head, 80);
    std::uint32_t n = 0;
    for (auto& a : all) n += std::uint32_t(mesh::triangles(a.m).size());
    out.write(reinterpret_cast<const char*>(&n), 4);
    for (auto& a : all)
      for (auto& t : mesh::triangles(a.m)) {
        const Vec3 nn = (a.m.v[t[1]] - a.m.v[t[0]]).cross(a.m.v[t[2]] - a.m.v[t[0]]).normalized();
        float f[12] = {float(nn.x), float(nn.y), float(nn.z)};
        for (int i = 0; i < 3; ++i) f[3 + 3 * i] = float(a.m.v[t[i]].x), f[4 + 3 * i] = float(a.m.v[t[i]].y), f[5 + 3 * i] = float(a.m.v[t[i]].z);
        out.write(reinterpret_cast<const char*>(f), 48);
        const std::uint16_t zero = 0;
        out.write(reinterpret_cast<const char*>(&zero), 2);
      }
  } else if (ext == "obj") {
    out << "# " AK_APP_NAME ", millimetres\n";
    int base = 1;
    for (auto& a : all) {
      const auto n = mesh::normals(a.m);
      std::string name = a.name;
      std::replace(name.begin(), name.end(), '\n', ' ');
      out << "o " << name << "\n";
      for (auto& p : a.m.v) out << "v " << p.x << ' ' << p.y << ' ' << p.z << "\n";
      const bool uv = !a.m.uv.empty();
      // Each kind of line needs its own running number; without coordinates a zero keeps them level.
      for (std::size_t i = 0; i < a.m.v.size(); ++i) out << "vt " << (uv ? a.m.uv[i][0] : 0) << ' ' << (uv ? a.m.uv[i][1] : 0) << "\n";
      for (auto& p : n) out << "vn " << p.x << ' ' << p.y << ' ' << p.z << "\n";
      for (auto& f : a.m.f) {
        out << 'f';
        for (int i = 0; i < f.size(); ++i) out << ' ' << f[i] + base << '/' << f[i] + base << '/' << f[i] + base;
        out << "\n";
      }
      base += int(a.m.v.size());
    }
  } else {
    std::vector<MeshPtr> parts;
    for (auto& a : all) parts.push_back(std::make_shared<Mesh>(std::move(a.m)));
    const Mesh m = parts.size() == 1 ? *parts[0] : mesh::joined(parts);
    const auto n = mesh::normals(m);
    out << "ply\nformat ascii 1.0\ncomment " AK_APP_NAME ", millimetres\nelement vertex " << m.v.size()
        << "\nproperty double x\nproperty double y\nproperty double z\nproperty float nx\nproperty float ny\nproperty float nz\n";
    const bool c = !m.color.empty();
    if (c) out << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    out << "element face " << m.f.size() << "\nproperty list uchar int vertex_indices\nend_header\n";
    for (std::size_t i = 0; i < m.v.size(); ++i) {
      out << m.v[i].x << ' ' << m.v[i].y << ' ' << m.v[i].z << ' ' << float(n[i].x) << ' ' << float(n[i].y) << ' ' << float(n[i].z);
      if (c) out << ' ' << int(m.color[i].r) << ' ' << int(m.color[i].g) << ' ' << int(m.color[i].b);
      out << "\n";
    }
    for (auto& f : m.f) {
      out << f.size();
      for (int i = 0; i < f.size(); ++i) out << ' ' << f[i];
      out << "\n";
    }
  }
  if (!out) throw std::runtime_error("could not write " + path);
}

}  // namespace ak::io::meshio
