#include <akriti/edge_looks.hpp>

#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <sstream>

namespace ak::edgelooks {
namespace {

constexpr const char* kHidden = "HiddenEdges";
constexpr const char* kSoft = "SoftEdges";

// By edge number: the names of the faces around it.
std::vector<std::string> keys(const Object& o) {
  TopTools_IndexedMapOfShape faces, edges;
  TopExp::MapShapes(o.shape, TopAbs_FACE, faces);
  TopExp::MapShapes(o.shape, TopAbs_EDGE, edges);
  TopTools_IndexedDataMapOfShapeListOfShape around;
  TopExp::MapShapesAndAncestors(o.shape, TopAbs_EDGE, TopAbs_FACE, around);
  std::vector<std::string> out(std::size_t(edges.Extent()) + 1);
  for (int i = 1; i <= edges.Extent(); ++i) {
    std::vector<std::string> names;
    const int k = around.FindIndex(edges(i));
    if (k > 0)
      for (TopTools_ListIteratorOfListOfShape f(around.FindFromIndex(k)); f.More(); f.Next()) {
        const int n = faces.FindIndex(f.Value());
        if (n > 0 && std::size_t(n) <= o.names.faces.size()) names.push_back(o.names.faces[std::size_t(n - 1)]);
      }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::string key;
    for (auto& n : names) key += n + "|";
    out[std::size_t(i)] = key.empty() ? "#" + std::to_string(i) : key;
  }
  return out;
}

std::set<std::string> read(const Object& o, const char* field) {
  std::set<std::string> out;
  if (auto it = o.userText.find(field); it != o.userText.end()) {
    std::istringstream in(it->second);
    for (std::string line; std::getline(in, line);)
      if (!line.empty()) out.insert(line);
  }
  return out;
}

void write(Object& o, const char* field, const std::set<std::string>& all) {
  std::string text;
  for (auto& k : all) text += k + "\n";
  if (text.empty()) o.userText.erase(field);
  else o.userText[field] = text;
}

}  // namespace

bool hide(Object& object, int edge, bool soften) {
  if (object.shape.IsNull() || object.block) return false;
  const auto k = keys(object);
  if (edge < 1 || std::size_t(edge) >= k.size()) return false;
  auto add = [&](const char* field) {
    auto all = read(object, field);
    all.insert(k[std::size_t(edge)]);
    write(object, field, all);
  };
  add(kHidden);
  if (soften) add(kSoft);
  return true;
}

bool showAll(Object& object) { return object.userText.erase(kHidden) + object.userText.erase(kSoft) > 0; }

std::set<int> hidden(const Object& object, bool softOnly) {
  std::set<int> out;
  if (!object.userText.count(softOnly ? kSoft : kHidden) || object.shape.IsNull()) return out;
  const auto wanted = read(object, softOnly ? kSoft : kHidden);
  const auto k = keys(object);
  for (std::size_t i = 1; i < k.size(); ++i)
    if (wanted.count(k[i])) out.insert(int(i));
  return out;
}

void apply(DisplayMesh& m, const Object& object) {
  const auto gone = hidden(object);
  if (gone.empty()) return;
  const auto soft = hidden(object, true);
  std::vector<std::array<float, 6>> across;  // the pieces of the softened edges
  std::vector<float> points;
  std::vector<std::uint32_t> of;
  for (std::size_t s = 0; s < m.segmentEdge.size(); ++s) {
    const int edge = int(m.segmentEdge[s] & 0x0fffffffu);
    const float* p = m.edgePoints.data() + s * 6;
    if (soft.count(edge)) across.push_back({p[0], p[1], p[2], p[3], p[4], p[5]});
    if (edge && gone.count(edge)) continue;
    points.insert(points.end(), p, p + 6);
    of.push_back(m.segmentEdge[s]);
  }
  m.edgePoints = std::move(points);
  m.segmentEdge = std::move(of);
  if (across.empty() || m.normals.size() != m.positions.size()) return;
  // Smooth across: the corners of different faces that meet on a softened edge take one normal.
  const float size = m.box.valid() ? float(m.box.diagonal()) : 1.f;
  const float grid = std::max(size * 1e-5f, 1e-4f), reach = std::max(size * 2e-3f, 1e-3f);
  std::map<std::array<long long, 3>, std::vector<std::size_t>> at;
  for (std::size_t v = 0; v < m.positions.size() / 3; ++v)
    at[{std::llround(m.positions[v * 3] / grid), std::llround(m.positions[v * 3 + 1] / grid), std::llround(m.positions[v * 3 + 2] / grid)}].push_back(v);
  auto near = [&](const float* p) {
    for (auto& s : across) {
      const float d[3] = {s[3] - s[0], s[4] - s[1], s[5] - s[2]}, w[3] = {p[0] - s[0], p[1] - s[1], p[2] - s[2]};
      const float len = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
      const float t = len > 0 ? std::clamp((w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / len, 0.f, 1.f) : 0.f;
      const float g[3] = {w[0] - d[0] * t, w[1] - d[1] * t, w[2] - d[2] * t};
      if (g[0] * g[0] + g[1] * g[1] + g[2] * g[2] <= reach * reach) return true;
    }
    return false;
  };
  for (auto& [key, corners] : at) {
    if (corners.size() < 2 || !near(m.positions.data() + corners[0] * 3)) continue;
    float n[3] = {0, 0, 0};
    for (auto v : corners)
      for (int k = 0; k < 3; ++k) n[k] += m.normals[v * 3 + std::size_t(k)];
    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-6f) continue;
    for (auto v : corners)
      for (int k = 0; k < 3; ++k) m.normals[v * 3 + std::size_t(k)] = n[k] / len;
  }
}

}  // namespace ak::edgelooks
