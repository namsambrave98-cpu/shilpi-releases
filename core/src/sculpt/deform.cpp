// Tools on the whole form, and detail that can be taken back: sliders that smooth, inflate, bend and
// twist all free points at once, the move gizmo, the morph target, layers and projection.
#include <akriti/sculpt/session.hpp>

#include "internal.hpp"
#include "session_impl.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ak::sculpt {
namespace {

constexpr float kPi = 3.14159265f;

float hashAt(int x, int y, int z) {
  std::uint32_t h = std::uint32_t(x) * 73856093u ^ std::uint32_t(y) * 19349663u ^ std::uint32_t(z) * 83492791u;
  h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
  return float(h & 0xffffff) / float(0x7fffff) - 1;  // -1..1
}
// Smooth noise with features about one unit across.
float noiseAt(const V3& p) {
  const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
  const float u = session::smooth01(p.x - float(x)), v = session::smooth01(p.y - float(y)), w = session::smooth01(p.z - float(z));
  auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  auto plane = [&](int k) { return mix(mix(hashAt(x, y, k), hashAt(x + 1, y, k), u), mix(hashAt(x, y + 1, k), hashAt(x + 1, y + 1, k), u), v); };
  return mix(plane(z), plane(z + 1), w);
}

// The neighbours each point is evened with: along an open, creased or (when asked) polygroup border line
// only those on the line; where such lines meet, none, so that the corner stays.
struct Rings {
  std::vector<int> start, to;
};
Rings rings(const Topo& tp, const std::vector<std::uint8_t>& hidden, bool groups) {
  struct Side {
    std::uint64_t key;
    std::uint16_t group;
    bool crease;
  };
  std::vector<Side> sides;
  sides.reserve(tp.t.size() * 3);
  for (std::size_t f = 0; f < tp.t.size(); ++f) {
    if (!tp.alive(int(f)) || hidden[f]) continue;
    const Tri& t = tp.t[f];
    for (int k = 0; k < 3; ++k) {
      const int a = t[k], b = t[(k + 1) % 3];
      if (tp.mate[f] == k) continue;  // the side that halves a square is no neighbour
      sides.push_back({edgeKey(a, b), tp.group[f], (tp.crease[f] >> k & 1) != 0});
    }
  }
  std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.key < b.key; });
  struct Edge {
    int a, b;
    bool line;
  };
  std::vector<Edge> edges;
  std::vector<std::uint8_t> onLine(tp.v.size(), 0);
  for (std::size_t i = 0; i < sides.size();) {
    std::size_t j = i;
    bool line = false;
    for (; j < sides.size() && sides[j].key == sides[i].key; ++j) line = line || sides[j].crease || (groups && sides[j].group != sides[i].group);
    line = line || j - i == 1;
    const int a = int(sides[i].key >> 32), b = int(sides[i].key & 0xffffffffu);
    edges.push_back({a, b, line});
    if (line) {
      if (onLine[std::size_t(a)] < 3) ++onLine[std::size_t(a)];
      if (onLine[std::size_t(b)] < 3) ++onLine[std::size_t(b)];
    }
    i = j;
  }
  Rings r;
  r.start.assign(tp.v.size() + 1, 0);
  auto takes = [&](int p, bool line) { return onLine[std::size_t(p)] == 0 || (line && onLine[std::size_t(p)] < 3); };
  for (const Edge& e : edges) {
    if (takes(e.a, e.line)) ++r.start[std::size_t(e.a) + 1];
    if (takes(e.b, e.line)) ++r.start[std::size_t(e.b) + 1];
  }
  for (std::size_t i = 1; i < r.start.size(); ++i) r.start[i] += r.start[i - 1];
  r.to.resize(std::size_t(r.start.back()));
  std::vector<int> at(r.start.begin(), r.start.end() - 1);
  for (const Edge& e : edges) {
    if (takes(e.a, e.line)) r.to[std::size_t(at[std::size_t(e.a)]++)] = e.b;
    if (takes(e.b, e.line)) r.to[std::size_t(at[std::size_t(e.b)]++)] = e.a;
  }
  return r;
}

}  // namespace

const char* formName(Form f) {
  static const char* n[] = {"Smooth", "Relax", "Inflate", "Polish", "PolishByFeatures", "Sharpen", "Noise", "Bend", "Twist", "Taper", "Stretch"};
  static_assert(sizeof n / sizeof *n == std::size_t(Form::Count));
  return n[std::size_t(f)];
}

V3 Session::freeCentre() const {
  V3 sum;
  float total = 0;
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p) {
    const float w = 1 - d_->tp.mask[p];
    if (w > 0 && d_->visible(int(p))) sum += d_->tp.v[p] * w, total += w;
  }
  return total > 0 ? sum / total : V3{};
}

std::uint64_t Session::Impl::faceKey() const {
  std::uint64_t h = 1469598103934665603ull ^ tp.v.size();
  for (const Tri& t : tp.t)
    for (int k = 0; k < 3; ++k) h = (h ^ std::uint64_t(std::uint32_t(t[k]))) * 1099511628211ull;
  return h;
}

void Session::Impl::tie(Step& s) {
  if (kept.empty() || !s.topology || kept.faces == faceKey()) return;
  if (!s.kept) s.kept = std::make_shared<Kept>(kept);
  kept = {};
  note = "Layers and the morph target were dropped: the mesh's faces changed (Undo brings them back)";
}

void Session::Impl::shift(int p, const V3& to) {
  if (tp.v[std::size_t(p)] == to) return;
  saveVert(p);
  tp.v[std::size_t(p)] = to;
  moved.push_back(p);
}

// One undo step of points moving, with the layers and morph target as they were.
template <class F>
void Session::Impl::reshape(std::shared_ptr<Kept> before, F&& change) {
  stroking = true, ++stroke, begin();
  moved.clear();
  change();
  stroking = false;
  renormal(moved);
  moved.clear();
  refit();
  if (step.verts.empty() && !before) return;
  step.kept = std::move(before);
  keep(std::move(step));
  step = {};
}

bool Session::deform(const FormChange& c) {
  endStroke();
  Impl& d = *d_;
  const float a = std::clamp(c.amount, -1.0f, 1.0f);
  if (a == 0 || c.form == Form::Count) return false;
  std::vector<int> free;
  for (std::size_t p = 0; p < d.tp.v.size(); ++p)
    if (d.visible(int(p)) && d.tp.mask[p] < 1) free.push_back(int(p));
  if (free.empty()) return false;
  const Box3 b = box();
  const V3 mid = (b.lo + b.hi) * 0.5f;
  const float diag = (b.hi - b.lo).length();
  std::vector<V3> to(d.tp.v);
  const Form f = c.form;
  if (f == Form::Smooth || f == Form::Relax || f == Form::Polish || f == Form::PolishByFeatures || f == Form::Sharpen) {
    const Rings r = rings(d.tp, d.hidden, f == Form::PolishByFeatures);
    const bool polish = f == Form::Polish || f == Form::PolishByFeatures;
    const int rounds = f == Form::Sharpen ? 2 : 1 + int(std::abs(a) * (polish ? 29 : 19));
    std::vector<V3> next;
    for (int round = 0; round < rounds * (polish ? 2 : 1); ++round) {
      // Polish takes a step in and a slightly longer one out (Taubin), so that the form keeps its size.
      const float k = f == Form::Sharpen ? -std::abs(a) * 0.6f : polish ? (round % 2 ? -0.53f : 0.5f) : 0.5f;
      next = to;
      parallelFor(free.size(), 5000, [&](std::size_t from, std::size_t end) {
        for (std::size_t i = from; i < end; ++i) {
          const std::size_t p = std::size_t(free[i]);
          const int n0 = r.start[p], n1 = r.start[p + 1];
          if (n0 == n1) continue;
          V3 sum;
          for (int j = n0; j < n1; ++j) sum += to[std::size_t(r.to[std::size_t(j)])];
          V3 m = (sum / float(n1 - n0) - to[p]) * (k * (1 - d.tp.mask[p]));
          if (f == Form::Relax) m -= d.n[p] * m.dot(d.n[p]);
          next[p] = to[p] + m;
        }
      });
      to.swap(next);
    }
  } else {
    const int ax = std::clamp(c.axis, 0, 2), u = (ax + 1) % 3, v = (ax + 2) % 3;
    const float length = std::max(b.hi[ax] - b.lo[ax], 1e-6f);
    const float size = c.size > 0 ? c.size : diag / 20;
    for (int p : free) {
      const V3 was = d.tp.v[std::size_t(p)], n = d.n[std::size_t(p)];
      V3 q = was;
      const float t = (was[ax] - mid[ax]) / length;
      switch (f) {
        case Form::Inflate: q = was + n * (a * diag * 0.02f); break;
        case Form::Noise: {
          float h = 0;
          if (c.alpha) {  // the alpha tiled from three sides, each as far as the surface faces it
            auto tile = [&](float x, float y) { return c.alpha->sample(2 * (x / size - std::floor(x / size)) - 1, 2 * (y / size - std::floor(y / size)) - 1); };
            const V3 w{n.x * n.x, n.y * n.y, n.z * n.z};
            h = (w.x * tile(was.y, was.z) + w.y * tile(was.z, was.x) + w.z * tile(was.x, was.y)) / std::max(w.x + w.y + w.z, 1e-6f);
          } else {
            h = noiseAt(was / size) + 0.4f * noiseAt(was / (size * 0.37f));
          }
          q = was + n * (a * size * 0.25f * h);
          break;
        }
        case Form::Twist: {
          const float g = a * kPi * t, ca = std::cos(g), sa = std::sin(g), x = was[u] - mid[u], y = was[v] - mid[v];
          q[u] = mid[u] + x * ca - y * sa, q[v] = mid[v] + x * sa + y * ca;
          break;
        }
        case Form::Taper: {
          const float s = std::max(0.05f, 1 + 2 * a * t);
          q[u] = mid[u] + (was[u] - mid[u]) * s, q[v] = mid[v] + (was[v] - mid[v]) * s;
          break;
        }
        case Form::Stretch: {
          const float s = std::max(0.05f, 1 + a), thin = 1 / std::sqrt(s);
          q[ax] = mid[ax] + (was[ax] - mid[ax]) * s;
          q[u] = mid[u] + (was[u] - mid[u]) * thin, q[v] = mid[v] + (was[v] - mid[v]) * thin;
          break;
        }
        case Form::Bend: {
          // The axis is bent into an arc towards the next one.
          const float g = a * kPi, radius = length / g, side = was[u] - mid[u];
          q[ax] = mid[ax] + (radius - side) * std::sin(g * t);
          q[u] = mid[u] + radius - (radius - side) * std::cos(g * t);
          break;
        }
        default: break;
      }
      to[std::size_t(p)] = was + (q - was) * (1 - d.tp.mask[std::size_t(p)]);
    }
  }
  const std::size_t before = d.undo.size(), edits = d.edits;
  d.reshape(nullptr, [&] {
    for (int p : free) d.shift(p, to[std::size_t(p)]);
  });
  return d.undo.size() != before || d.edits != edits;
}

bool Session::movePoints(const std::vector<V3>& finest) {
  endStroke();
  Impl& d = *d_;
  const int was = level();
  if (d.gaps()) return false;
  if (was < levels()) goTo(levels());
  if (finest.size() != d.tp.v.size()) {
    if (was < level()) undo(), d.redo.clear();
    return false;
  }
  std::shared_ptr<Kept> before;
  if (d.kept.recording >= 0 && d.kept.base && d.kept.base->size() == finest.size()) {  // no part of what is being recorded
    before = std::make_shared<Kept>(d.kept);
    std::vector<V3> base(*d.kept.base);
    for (std::size_t p = 0; p < base.size(); ++p) base[p] += finest[p] - d.tp.v[p];
    d.kept.base = std::make_shared<const std::vector<V3>>(std::move(base));
  }
  d.reshape(std::move(before), [&] {
    for (std::size_t p = 0; p < finest.size(); ++p) d.shift(int(p), finest[p]);
  });
  if (was < levels()) goTo(was);
  return true;
}

// ---- the gizmo ----------------------------------------------------------------------------------------

bool Session::beginTransform() {
  endStroke();
  Impl& d = *d_;
  d.stroking = true, ++d.stroke, d.begin();
  for (std::size_t p = 0; p < d.tp.v.size(); ++p)
    if (d.visible(int(p)) && d.tp.mask[p] < 1) d.saveVert(int(p));
  d.transforming = !d.step.verts.empty();
  if (!d.transforming) d.stroking = false;
  return d.transforming;
}

void Session::transform(const std::array<float, 12>& m) {
  Impl& d = *d_;
  if (!d.transforming) return;
  d.moved.clear();
  for (const VertSave& s : d.step.verts) {
    const V3 o = s.p;
    const V3 q{m[0] * o.x + m[1] * o.y + m[2] * o.z + m[3], m[4] * o.x + m[5] * o.y + m[6] * o.z + m[7], m[8] * o.x + m[9] * o.y + m[10] * o.z + m[11]};
    d.tp.v[std::size_t(s.i)] = o + (q - o) * (1 - s.mask);
    d.moved.push_back(s.i);
  }
  d.renormal(d.moved);
  d.moved.clear();
  d.refit();
}

void Session::endTransform() {
  Impl& d = *d_;
  if (!d.transforming) return;
  if (std::all_of(d.step.verts.begin(), d.step.verts.end(), [&](const VertSave& s) { return d.tp.v[std::size_t(s.i)] == s.p; })) d.step.verts.clear();
  d.transforming = false;
  endStroke();
}

// ---- morph target ----------------------------------------------------------------------------------

void Session::storeMorph() {
  endStroke();
  d_->kept.morph = std::make_shared<const std::vector<V3>>(d_->tp.v);
  d_->kept.faces = d_->faceKey();
}
bool Session::hasMorph() const { return d_->kept.morph != nullptr; }
void Session::deleteMorph() {
  endStroke();
  d_->kept.morph.reset();
}
bool Session::switchMorph() {
  endStroke();
  Impl& d = *d_;
  if (!d.kept.morph) return false;
  auto before = std::make_shared<Kept>(d.kept);
  const auto target = d.kept.morph;
  d.kept.morph = std::make_shared<const std::vector<V3>>(d.tp.v);
  d.reshape(std::move(before), [&] {
    for (std::size_t p = 0; p < d.tp.v.size() && p < target->size(); ++p)
      if (d.tp.fan(int(p)).size()) d.shift(int(p), (*target)[p]);
  });
  return true;
}

// ---- layers ----------------------------------------------------------------------------------------

// What was done while a layer was recording goes into it.
void Session::Impl::fold() {
  if (kept.recording < 0 || !kept.base) return;
  Layer& l = kept.layers[std::size_t(kept.recording)];
  std::vector<V3> off(*l.offsets);
  for (std::size_t p = 0; p < off.size() && p < tp.v.size(); ++p) off[p] += tp.v[p] - (*kept.base)[p];
  l.offsets = std::make_shared<const std::vector<V3>>(std::move(off));
  kept.recording = -1;
  kept.base.reset();
}
void Session::Impl::addOffsets(const Layer& l, float times) {
  if (times != 0 && kept.recording >= 0 && kept.base) {  // not part of what is being recorded
    std::vector<V3> base(*kept.base);
    for (std::size_t p = 0; p < l.offsets->size() && p < base.size(); ++p) base[p] += (*l.offsets)[p] * times;
    kept.base = std::make_shared<const std::vector<V3>>(std::move(base));
  }
  for (std::size_t p = 0; p < l.offsets->size() && p < tp.v.size(); ++p)
    if (times != 0 && (*l.offsets)[p].length2() > 0 && tp.fan(int(p)).size()) shift(int(p), tp.v[p] + (*l.offsets)[p] * times);
}

std::vector<LayerInfo> Session::layers() const {
  std::vector<LayerInfo> out;
  for (std::size_t i = 0; i < d_->kept.layers.size(); ++i)
    out.push_back({d_->kept.layers[i].name, d_->kept.layers[i].strength, int(i) == d_->kept.recording});
  return out;
}
int Session::addLayer(const std::string& name) {
  endStroke();
  Impl& d = *d_;
  auto before = std::make_shared<Kept>(d.kept);
  d.fold();
  d.kept.layers.push_back({name, 1, std::make_shared<const std::vector<V3>>(d.tp.v.size())});
  d.kept.recording = int(d.kept.layers.size()) - 1;
  d.kept.base = std::make_shared<const std::vector<V3>>(d.tp.v);
  d.kept.faces = d.faceKey();
  d.reshape(std::move(before), [] {});
  return int(d.kept.layers.size()) - 1;
}
void Session::stopRecording() {
  endStroke();
  Impl& d = *d_;
  if (d.kept.recording < 0) return;
  auto before = std::make_shared<Kept>(d.kept);
  d.fold();
  d.reshape(std::move(before), [] {});
}
bool Session::recordLayer(int i) {
  endStroke();
  Impl& d = *d_;
  if (i < 0 || i >= int(d.kept.layers.size()) || i == d.kept.recording) return false;
  auto before = std::make_shared<Kept>(d.kept);
  d.fold();
  d.reshape(std::move(before), [&] {
    Layer& l = d.kept.layers[std::size_t(i)];
    d.addOffsets(l, 1 - l.strength);  // recorded at full strength
    l.strength = 1;
    d.kept.recording = i;
    d.kept.base = std::make_shared<const std::vector<V3>>(d.tp.v);
  });
  return true;
}
bool Session::setLayerStrength(int i, float strength) {
  endStroke();
  Impl& d = *d_;
  if (i < 0 || i >= int(d.kept.layers.size()) || i == d.kept.recording) return false;
  if (strength == d.kept.layers[std::size_t(i)].strength) return false;
  auto before = std::make_shared<Kept>(d.kept);
  d.reshape(std::move(before), [&] {
    Layer& l = d.kept.layers[std::size_t(i)];
    d.addOffsets(l, strength - l.strength);
    l.strength = strength;
  });
  return true;
}
bool Session::deleteLayer(int i) { return d_->dropLayer(*this, i, false); }
bool Session::bakeLayer(int i) { return d_->dropLayer(*this, i, true); }
bool Session::Impl::dropLayer(Session& s, int i, bool keepShape) {
  s.endStroke();
  if (i < 0 || i >= int(kept.layers.size())) return false;
  auto before = std::make_shared<Kept>(kept);
  if (i == kept.recording) fold();
  reshape(std::move(before), [&] {
    const Layer l = kept.layers[std::size_t(i)];
    if (!keepShape) addOffsets(l, -l.strength);
    kept.layers.erase(kept.layers.begin() + i);
    if (kept.recording > i) --kept.recording;
  });
  return true;
}

std::string Session::takeNote() { return std::exchange(d_->note, {}); }

// ---- projection ------------------------------------------------------------------------------------

bool Session::projectFrom(const TriMesh& source, float distance) {
  endStroke();
  Impl& d = *d_;
  TriMesh m;
  m.v = d.tp.v;
  m.mask.assign(m.v.size(), 1);
  for (std::size_t p = 0; p < m.v.size(); ++p)
    if (d.visible(int(p))) m.mask[p] = d.tp.mask[p];
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    if (d.tp.alive(int(f)) && !d.hidden[f]) m.t.push_back(d.tp.t[f]);
  if (!projectDetail(m, source, distance)) return false;
  const std::size_t before = d.undo.size();
  d.reshape(nullptr, [&] {
    for (std::size_t p = 0; p < m.v.size(); ++p)
      if (m.mask[p] < 1) d.shift(int(p), m.v[p]);
  });
  return d.undo.size() != before;
}

}  // namespace ak::sculpt
