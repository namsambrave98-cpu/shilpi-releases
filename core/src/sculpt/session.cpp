// The brush session (session.hpp).
#include <akriti/sculpt/session.hpp>

#include "session_impl.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <numeric>
#include <sstream>

namespace ak::sculpt {

const char* brushName(Brush b) {
  static const char* n[] = {"Standard", "Clay", "ClayBuildup", "Move", "SnakeHook", "Inflate", "Pinch", "Crease",
                            "DamStandard", "Flatten", "hPolish", "TrimDynamic", "Layer", "Nudge", "Smooth", "Mask", "PaintGroup",
                            "ClayStrips", "Scrape", "Fill", "ScrapePlanes", "ElasticMove", "MoveTopological", "Blob", "Magnify", "Twist", "Relax", "Morph"};
  static_assert(sizeof n / sizeof *n == std::size_t(Brush::Count));
  return n[std::size_t(b)];
}
const char* brushHelp(Brush b) {
  static const char* n[] = {"Raises the surface along its normal. Alt presses it in.",
                            "Fills up to a plane just above the surface, like pressing clay on.",
                            "Builds up clay fast, stroke over stroke.",
                            "Grabs and pulls what is under the brush.",
                            "Pulls long shapes out; use with Sculptris Pro.",
                            "Swells every point along its own normal.",
                            "Gathers the surface towards the middle of the brush.",
                            "Cuts a sharp fold. Alt raises a ridge.",
                            "A fine, deep cut for folds and seams. Alt for a sharp edge.",
                            "Levels the surface to its average plane.",
                            "Shaves the high places flat, leaving the low ones.",
                            "Trims flat planes into the form.",
                            "Raises by one even height however often the stroke crosses.",
                            "Pushes the surface along in the direction of the stroke.",
                            "Evens out the surface (Shift with any brush).",
                            "Paints what must not move (Ctrl with any brush). Alt takes it off.",
                            "Paints a polygroup, a new one for each stroke. Alt paints it back to none.",
                            "Lays flat, square strips of clay along the stroke.",
                            "Scrapes the high places down to a flat. Alt fills instead.",
                            "Fills the hollows up to a flat. Alt scrapes instead.",
                            "Scrapes two faces at once and leaves a sharp ridge between them.",
                            "Pulls as rubber does: the whole neighbourhood follows, less the farther off.",
                            "Pulls what joins along the surface, leaving what only lies near.",
                            "Swells into a round blob.",
                            "Spreads the surface out from the middle of the brush.",
                            "Turns what is under the brush about its middle; drag sideways.",
                            "Evens out the triangles and keeps the shape.",
                            "Brushes the surface back towards the stored morph target."};
  return n[std::size_t(b)];
}

bool grabs(Brush b) { return b == Brush::Move || b == Brush::ElasticMove || b == Brush::MoveTopological || b == Brush::Twist; }

const char* falloffName(Falloff f) {
  static const char* n[] = {"Smooth", "Sphere", "Root", "Sharp", "Linear", "Constant", "Own"};
  return n[std::size_t(f)];
}
float falloffAt(Falloff f, const std::array<float, 5>& own, float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  switch (f) {
    case Falloff::Sphere: return std::sqrt(1 - x * x);
    case Falloff::Root: return std::sqrt(1 - x);
    case Falloff::Sharp: return (1 - x) * (1 - x);
    case Falloff::Linear: return 1 - x;
    case Falloff::Constant: return 1;
    case Falloff::Own: {
      const float at = x * 4;
      const int i = std::min(3, int(at));
      return std::clamp(own[std::size_t(i)] + (own[std::size_t(i + 1)] - own[std::size_t(i)]) * (at - float(i)), 0.0f, 1.0f);
    }
    default: return 1 - session::smooth01(x);
  }
}

std::string writePreset(const BrushPreset& p) {
  std::ostringstream o;
  o.imbue(std::locale::classic());
  o.precision(9);
  o << "brush1 " << brushName(p.brush) << ' ' << p.size << ' ' << p.intensity << ' ' << p.focal << ' ' << falloffName(p.feel.falloff);
  for (float x : p.feel.own) o << ' ' << x;
  o << ' ' << p.feel.accumulate << ' ' << p.feel.byPart << ' ' << p.feel.byGroup << ' ' << p.feel.byRim << ' ' << p.feel.byReach << ' '
    << p.feel.planeOffset << ' ' << p.name;
  return o.str();
}
bool readPreset(const std::string& line, BrushPreset& out) {
  std::istringstream in(line);
  in.imbue(std::locale::classic());
  std::string tag, brush, curve;
  BrushPreset p;
  if (!(in >> tag >> brush >> p.size >> p.intensity >> p.focal >> curve) || tag != "brush1") return false;
  for (float& x : p.feel.own) in >> x;
  in >> p.feel.accumulate >> p.feel.byPart >> p.feel.byGroup >> p.feel.byRim >> p.feel.byReach >> p.feel.planeOffset;
  if (!in) return false;
  std::getline(in >> std::ws, p.name);
  while (!p.name.empty() && (p.name.back() == '\r' || p.name.back() == ' ')) p.name.pop_back();
  int b = 0, f = 0;
  while (b < int(Brush::Count) && brush != brushName(Brush(b))) ++b;
  while (f < int(Falloff::Count) && curve != falloffName(Falloff(f))) ++f;
  if (b == int(Brush::Count) || f == int(Falloff::Count) || p.name.empty()) return false;
  p.brush = Brush(b), p.feel.falloff = Falloff(f);
  out = std::move(p);
  return true;
}

Session::Session(const TriMesh& m) : d_(std::make_unique<Impl>()) {
  d_->tp.load(m);
  d_->tp.hooks = d_.get();
  d_->grow();
  d_->buildLeaves();
  d_->allNormals();
}
Session::~Session() = default;

bool Session::raycast(const V3& o, const V3& dir, Hit& hit) const {
  const V3 inv{1 / (dir.x != 0 ? dir.x : 1e-30f), 1 / (dir.y != 0 ? dir.y : 1e-30f), 1 / (dir.z != 0 ? dir.z : 1e-30f)};
  std::vector<std::pair<float, int>> order;
  for (std::size_t i = 0; i < d_->leaves.size(); ++i) {
    const Leaf& l = d_->leaves[i];
    if (l.faces.empty()) continue;
    float t0 = 0, t1 = 1e30f;
    for (int a = 0; a < 3; ++a) {
      float x = (l.box.lo[a] - o[a]) * inv[a], y = (l.box.hi[a] - o[a]) * inv[a];
      if (x > y) std::swap(x, y);
      t0 = std::max(t0, x), t1 = std::min(t1, y * 1.00001f);
    }
    if (t0 <= t1) order.push_back({t0, int(i)});
  }
  std::sort(order.begin(), order.end());
  hit = {};
  for (auto [enter, li] : order) {
    if (enter > hit.t) break;
    for (int f : d_->leaves[std::size_t(li)].faces) {
      const Tri& t = d_->tp.t[std::size_t(f)];
      const V3 a = d_->tp.v[std::size_t(t[0])], e1 = d_->tp.v[std::size_t(t[1])] - a, e2 = d_->tp.v[std::size_t(t[2])] - a;
      const V3 p = dir.cross(e2);
      const float det = e1.dot(p);
      if (std::abs(det) < 1e-20f) continue;
      const V3 s = o - a;
      const float u = s.dot(p) / det;
      if (u < -1e-5f || u > 1 + 1e-5f) continue;
      const V3 q = s.cross(e1);
      const float v = dir.dot(q) / det;
      if (v < -1e-5f || u + v > 1 + 1e-5f) continue;
      const float tt = e2.dot(q) / det;
      if (tt <= 0 || tt >= hit.t) continue;
      hit.t = tt, hit.face = f;
      hit.normal = e1.cross(e2).normalized();
    }
  }
  if (hit.face < 0) return false;
  hit.point = o + dir * hit.t;
  return true;
}

V3 Session::normalAt(const V3& p, float radius, const V3& view) const {
  V3 sum;
  const float r2 = radius * radius;
  for (const Leaf& l : d_->leaves) {
    if (l.faces.empty() || l.box.distance2(p) > r2) continue;
    for (int f : l.faces) {
      const Tri& t = d_->tp.t[std::size_t(f)];
      const V3 c = d_->centreOf(f);
      if ((c - p).length2() > r2) continue;
      const V3 nn = d_->tp.normal(f);
      (void)t;
      if (nn.dot(view) > 0) sum += nn;
    }
  }
  return sum.length2() > 0 ? sum.normalized() : view;
}

void Session::beginStroke(const BrushSettings& s, const Symmetry& sym, const Detail& detail) {
  if (d_->stroking) endStroke();
  d_->brush = s, d_->sym = sym, d_->detail = detail;
  if (s.brush == Brush::Mask || s.brush == Brush::PaintGroup) d_->brush.wrap = false;  // they move nothing
  if (d_->brush.wrap) d_->brush.feel.byGroup = true;
  if (d_->levels.count() > 1) d_->detail.on = false;  // the levels stand on these faces
  d_->turn = turns(sym);
  d_->begin();
  if (s.brush == Brush::PaintGroup) d_->strokeGroup = s.group > 0 ? s.group : d_->nextGroup();
  d_->stroking = true;
  d_->startStroke();
  d_->grabbing = false;
  d_->grabbed.clear();
  ++d_->stroke;
}

void Session::dab(const Dab& d) {
  if (d_->stroking) d_->stamp(d);
}

void Session::endStroke() {
  if (!d_->stroking) return;
  // A pull that stretched the faces out gets its detail when it is let go.
  if (d_->grabbing && d_->detail.on && !d_->grabbed.empty()) {
    V3 c;
    float n = 0;
    for (auto& g : d_->grabbed) c += d_->tp.v[std::size_t(g.i)], n += 1;
    c = c / std::max(n, 1.0f);
    float r = 0;
    for (auto& g : d_->grabbed) r = std::max(r, (d_->tp.v[std::size_t(g.i)] - c).length());
    if (d_->turn.size() == 1) d_->refine(c, std::min(r, d_->brush.radius * 4), d_->detail.edge);
  }
  d_->stroking = false;
  d_->grabbed.clear();
  d_->splitBigLeaves();
  if (d_->step.verts.empty() && d_->step.faces.empty()) return;
  if (d_->step.topology) ++d_->topologySteps;
  d_->keep(std::move(d_->step));
  d_->step = {};
}

bool Session::stroking() const { return d_->stroking; }

bool Session::undo() {
  endStroke();
  if (d_->undo.empty()) return false;
  Step s = std::move(d_->undo.back());
  d_->undo.pop_back();
  d_->swapWith(s);
  d_->tie(s);  // a morph target made since goes with the faces it was made on
  if (s.topology) --d_->topologySteps;
  d_->redo.push_back(std::move(s));
  ++d_->edits;
  return true;
}
bool Session::redo() {
  endStroke();
  if (d_->redo.empty()) return false;
  Step s = std::move(d_->redo.back());
  d_->redo.pop_back();
  d_->swapWith(s);
  d_->tie(s);  // a morph target made since goes with the faces it was made on
  if (s.topology) ++d_->topologySteps;
  d_->undo.push_back(std::move(s));
  ++d_->edits;
  return true;
}
std::size_t Session::undoDepth() const { return d_->undo.size(); }
std::size_t Session::redoDepth() const { return d_->redo.size(); }
std::size_t Session::steps() const { return d_->letGo + d_->undo.size(); }
std::uint64_t Session::edits() const { return d_->edits; }
std::uint64_t Session::made() const { return d_->made; }

TriMesh Session::mesh() const { return d_->tp.store(); }

void Session::replace(const TriMesh& m) {
  endStroke();
  Step s;
  s.kind = Step::Whole;
  s.whole = d_->raw();
  s.hidden = d_->hiddenNow();
  std::swap(s.levels, d_->levels);
  d_->give(TriMesh(m));
  d_->done(std::move(s));
}

int Session::level() const { return d_->levels.level() + 1; }
int Session::levels() const { return d_->levels.count(); }

bool Session::divide(bool smooth) {
  endStroke();
  Levels& l = d_->levels;
  if (!l.above.empty() || d_->tp.faces() * 4 > kMaxTriangles) return false;
  Step s;
  s.smooth = smooth;
  s.hidden = d_->hiddenNow();
  std::vector<std::uint8_t> h = s.hidden;
  if (d_->gaps()) {  // the gaps go first, and undo has to bring them back
    s.kind = Step::Whole;
    s.whole = d_->raw();
    s.levels = l;
    TriMesh m = d_->tp.store();
    if (!h.empty()) h = d_->packed(h);
    l.divide(m, smooth);
    d_->give(std::move(m));
  } else {
    s.kind = Step::Divide;
    TriMesh m = d_->take();
    l.divide(m, smooth);
    d_->give(std::move(m));
  }
  if (!h.empty()) d_->setHidden(d_->finer(h));
  d_->done(std::move(s));
  return true;
}

bool Session::goTo(int level) {
  endStroke();
  const int to = level - 1, from = d_->levels.level();
  if (to < 0 || to >= d_->levels.count() || to == from) return false;
  Step s;
  s.kind = Step::Go;
  s.level = from;
  s.hidden = d_->hiddenNow();
  d_->go(to, s);
  d_->done(std::move(s));
  return true;
}

bool Session::deleteLower() {
  endStroke();
  if (d_->levels.below.empty()) return false;
  Step s;
  s.kind = Step::Cut;
  s.levels = d_->levels;
  d_->levels.below.clear();
  d_->done(std::move(s));
  return true;
}

bool Session::deleteHigher() {
  endStroke();
  if (d_->levels.above.empty()) return false;
  Step s;
  s.kind = Step::Cut;
  s.levels = d_->levels;
  d_->levels.above.clear();
  d_->done(std::move(s));
  return true;
}

TriMesh Session::finest() const {
  if (d_->levels.above.empty()) return mesh();
  TriMesh m{d_->tp.v, d_->tp.t, d_->tp.mask, d_->tp.mate, d_->tp.group, d_->tp.crease};
  Levels l;
  l.above = d_->levels.above;
  while (!l.above.empty()) l.up(m), l.below.clear();
  return m;
}

void Session::replaceAndRelevel(const TriMesh& base) {
  endStroke();
  Levels made;
  TriMesh m = relevel(base, finest(), made);
  Step s;
  s.kind = Step::Whole;
  s.whole = d_->raw();
  s.hidden = d_->hiddenNow();
  s.levels = std::move(d_->levels);
  d_->levels = std::move(made);
  d_->give(std::move(m));
  d_->done(std::move(s));
}

std::size_t Session::bytes() const {
  const auto& d = *d_;
  std::size_t n = d.n.size() * 52 + d.layerStamp.size() * 32 + d.faceLeaf.size() * 12 + d.tp.bytes() + d.levels.bytes();
  for (auto& l : d.leaves) n += sizeof(Leaf) + (l.faces.capacity() + l.away.capacity()) * 4;
  for (auto& s : d.undo) n += s.bytes();
  for (auto& s : d.redo) n += s.bytes();
  return n;
}

bool Session::sameTopology() const { return d_->topologySteps == 0; }
bool Session::changed() const { return !d_->undo.empty() || d_->lostTopology; }
const std::vector<V3>& Session::positions() const { return d_->tp.v; }
std::size_t Session::triangles() const { return d_->tp.faces(); }
std::size_t Session::points() const {
  if (d_->pointsAt != d_->versions) {
    std::size_t n = 0;
    for (std::size_t p = 0; p < d_->tp.v.size(); ++p) n += d_->tp.fan(int(p)).size() > 0;
    d_->pointsCache = {int(n)};
    d_->pointsAt = d_->versions;
  }
  return d_->pointsCache.empty() ? 0 : std::size_t(d_->pointsCache[0]);
}

Box3 Session::box() const {
  Box3 b;
  for (const Leaf& l : d_->leaves)
    if (!l.faces.empty()) b.add(l.box);
  return b;
}

double Session::surfaceArea() const {
  std::vector<double> part(d_->leaves.size(), 0);
  parallelFor(part.size(), 16, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i)
      for (const auto* list : {&d_->leaves[i].faces, &d_->leaves[i].away})
        for (int f : *list) part[i] += d_->tp.normal(f).length() / 2;
  });
  return std::accumulate(part.begin(), part.end(), 0.0);
}

float Session::meanEdge() const {
  double sum = 0;
  std::size_t n = 0;
  const std::size_t step = std::max<std::size_t>(1, d_->tp.t.size() / 4000);
  for (std::size_t f = 0; f < d_->tp.t.size(); f += step) {
    if (!d_->tp.alive(int(f))) continue;
    const Tri& t = d_->tp.t[f];
    for (int k = 0; k < 3; ++k) sum += (d_->tp.v[std::size_t(t[k])] - d_->tp.v[std::size_t(t[(k + 1) % 3])]).length(), ++n;
  }
  return n ? float(sum / double(n)) : 1;
}

namespace {
template <class F>
void changeMask(Session& s, F f) {
  TriMesh m = s.mesh();
  m.mask.resize(m.v.size(), 0);
  f(m);
  s.replace(m);
}
}  // namespace

void Session::fillMask(float value) {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->begin();
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p)
    if (d_->visible(int(p)) && d_->tp.mask[p] != value) d_->saveVert(int(p)), d_->tp.mask[p] = value;
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}
void Session::invertMask() {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->begin();
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p)
    if (d_->visible(int(p))) d_->saveVert(int(p)), d_->tp.mask[p] = 1 - d_->tp.mask[p];
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}
void Session::blurTheMask(bool sharpen) {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->begin();
  std::vector<float> to = d_->tp.mask;
  std::vector<int> ring;
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p) {
    if (!d_->visible(int(p))) continue;
    if (sharpen) {
      to[p] = std::clamp((d_->tp.mask[p] - 0.5f) * 3 + 0.5f, 0.0f, 1.0f);
      continue;
    }
    d_->tp.ring(int(p), ring);
    float s = d_->tp.mask[p];
    for (int q : ring) s += d_->tp.mask[std::size_t(q)];
    to[p] = s / float(ring.size() + 1);
  }
  for (std::size_t p = 0; p < to.size(); ++p)
    if (to[p] != d_->tp.mask[p]) d_->saveVert(int(p)), d_->tp.mask[p] = to[p];
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}

std::size_t Session::pieces() const { return d_->leaves.size(); }
std::uint64_t Session::pieceVersion(std::size_t i) const { return d_->leaves[i].version; }
std::uint64_t Session::layout() const { return d_->layout; }

void Session::fillPiece(std::size_t i, Piece& out, bool lines) const {
  out.verts.clear(), out.faces.clear(), out.lines.clear(), out.creases.clear();
  const Leaf& l = d_->leaves[i];
  const std::uint32_t pass = ++d_->piecePass;
  out.verts.reserve(l.faces.size() * 4);
  out.faces.reserve(l.faces.size() * 3);
  std::uint32_t count = 0;
  std::vector<std::uint16_t>& groupOf = d_->pieceGroup;
  groupOf.resize(d_->pieceMark.size());
  for (int f : l.faces) {
    const Tri& t = d_->tp.t[std::size_t(f)];
    const V3 nf = d_->tp.normal(f).normalized();
    const std::uint16_t group = d_->tp.group[std::size_t(f)];
    std::uint32_t own[3];
    int k = 0;
    auto put = [&](int p, const V3& normal) {
      const V3 v = d_->tp.v[std::size_t(p)];
      out.verts.insert(out.verts.end(), {v.x, v.y, v.z, normal.x, normal.y, normal.z, float(group) * 4 + 1 + d_->tp.mask[std::size_t(p)]});
      return count++;
    };
    for (int p : t) {
      // Beside a sharp edge between even faces the shading does not run round the corner.
      if (d_->n[std::size_t(p)].dot(nf) < 0.995f && nf.length2() > 0) {
        V3 sum, plain;
        float faces = 0;
        bool edge = false;
        for (int g : d_->tp.fan(p)) {
          const V3 raw = d_->tp.normal(g), u = raw.normalized();
          if (u.dot(nf) > 0.8f) sum += raw, plain += u, faces += 1;
          else edge = true;
        }
        if (edge && plain.length() > 0.985f * faces) {
          out.faces.push_back(own[k++] = put(p, sum.normalized()));
          continue;
        }
      }
      // A point between two groups is sent once for each.
      if (d_->pieceMark[std::size_t(p)] != pass || groupOf[std::size_t(p)] != group) {
        d_->pieceMark[std::size_t(p)] = pass;
        groupOf[std::size_t(p)] = group;
        d_->pieceIndex[std::size_t(p)] = put(p, d_->n[std::size_t(p)]);
      }
      out.faces.push_back(own[k++] = d_->pieceIndex[std::size_t(p)]);
    }
    for (k = 0; k < 3; ++k) {
      if (d_->tp.creased(f, k)) out.creases.push_back(own[k]), out.creases.push_back(own[(k + 1) % 3]);
      if (!lines) continue;
      const int g = d_->tp.mate[std::size_t(f)];
      const int a = t[k], b = t[(k + 1) % 3];
      if (g >= 0 && holds(d_->tp.t[std::size_t(g)], a) && holds(d_->tp.t[std::size_t(g)], b)) continue;  // inside a quad
      out.lines.push_back(own[k]), out.lines.push_back(own[(k + 1) % 3]);
    }
  }
}

}  // namespace ak::sculpt
