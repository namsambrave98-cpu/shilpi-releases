// Hiding, masks, polygroups and creases in a session (session.hpp).
#include "session_impl.hpp"

namespace ak::sculpt {

bool ScreenArea::contains(float x, float y) const {
  bool in = false;
  for (std::size_t i = 0, j = shape.size() - 1; i < shape.size(); j = i++) {
    const auto &a = shape[i], &b = shape[j];
    if ((a[1] > y) != (b[1] > y) && x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
  }
  return in;
}

namespace {

// Does the area take this place, turned this way?
bool takes(const ScreenArea& a, const V3& p, const V3& normal) {
  if (a.frontOnly && normal.dot(a.perspective ? a.eye - p : a.view) <= 0) return false;
  float x = 0, y = 0;
  return a.shape.size() > 2 && a.project(p, x, y) && a.contains(x, y);
}

}  // namespace

// ---- hiding --------------------------------------------------------------------------------------

// Every live face asked in turn; one undo step when anything changed.
template <class F>
bool Session::Impl::hideWhere(F&& hide) {
  std::vector<std::uint8_t> now(tp.t.size(), 0);
  parallelFor(tp.t.size(), 20000, [&](std::size_t a, std::size_t b) {
    for (std::size_t f = a; f < b; ++f)
      if (tp.alive(int(f))) now[f] = hide(int(f));
  });
  bool changed = false, any = false;
  for (std::size_t f = 0; f < tp.t.size() && !any; ++f) any = tp.alive(int(f)) && !now[f];
  if (!any) return false;                        // never all of it
  for (std::size_t f = 0; f < tp.t.size() && !changed; ++f) changed = tp.alive(int(f)) && now[f] != hidden[f];
  if (!changed) return false;
  Step s;
  s.kind = Step::Hide;
  s.hidden = hiddenNow();
  setHidden(now);
  keep(std::move(s));
  return true;
}

std::size_t Session::shownInArea(const ScreenArea& area) const {
  const Impl& d = *d_;
  std::size_t n = 0;
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    n += d.tp.alive(int(f)) && !d.hidden[f] && takes(area, d.centreOf(int(f)), d.tp.normal(int(f)));
  return n;
}

std::size_t Session::hiddenTriangles() const { return d_->hiddenCount(); }

bool Session::hideArea(const ScreenArea& area, bool inside) {
  endStroke();
  Impl& d = *d_;
  return d.hideWhere([&](int f) {
    if (d.hidden[std::size_t(f)]) return true;
    return takes(area, d.centreOf(f), d.tp.normal(f)) == inside;
  });
}

bool Session::showAll() {
  endStroke();
  return d_->hideWhere([](int) { return false; });
}

bool Session::invertVisible() {
  endStroke();
  return d_->hideWhere([&](int f) { return !d_->hidden[std::size_t(f)]; });
}

// A ring of faces more: those that touch a shown one at a point.
bool Session::growVisible() {
  endStroke();
  Impl& d = *d_;
  return d.hideWhere([&](int f) {
    if (!d.hidden[std::size_t(f)]) return false;
    for (int p : d.tp.t[std::size_t(f)])
      if (d.visible(p)) return false;
    return true;
  });
}

bool Session::shrinkVisible() {
  endStroke();
  Impl& d = *d_;
  auto atRim = [&](int p) {
    for (int f : d.tp.fan(p))
      if (d.hidden[std::size_t(f)]) return true;
    return false;
  };
  return d.hideWhere([&](int f) {
    if (d.hidden[std::size_t(f)]) return true;
    for (int p : d.tp.t[std::size_t(f)])
      if (atRim(p)) return true;
    return false;
  });
}

bool Session::hideGroup(int group, bool keepOnly) {
  endStroke();
  Impl& d = *d_;
  return d.hideWhere([&](int f) { return d.hidden[std::size_t(f)] || (int(d.tp.group[std::size_t(f)]) == group) != keepOnly; });
}

std::size_t Session::deleteHidden() {
  endStroke();
  const std::size_t gone = d_->hiddenCount();
  if (!gone || d_->levels.count() > 1 || gone == d_->tp.faces()) return 0;
  const std::vector<std::uint8_t> h = d_->packed(d_->hiddenNow());
  TriMesh m = d_->tp.store();
  std::vector<int> now(m.t.size(), -1);
  int n = 0;
  for (std::size_t f = 0; f < m.t.size(); ++f)
    if (!h[f]) now[f] = n++;
  for (std::size_t f = 0; f < m.t.size(); ++f) {
    const int to = now[f];
    if (to < 0) continue;
    m.t[std::size_t(to)] = m.t[f];
    if (!m.mate.empty()) m.mate[std::size_t(to)] = m.mate[f] >= 0 ? now[std::size_t(m.mate[f])] : -1;
    if (!m.group.empty()) m.group[std::size_t(to)] = m.group[f];
    if (!m.crease.empty()) m.crease[std::size_t(to)] = m.crease[f];
  }
  m.t.resize(std::size_t(n));
  if (!m.mate.empty()) m.mate.resize(m.t.size());
  if (!m.group.empty()) m.group.resize(m.t.size());
  if (!m.crease.empty()) m.crease.resize(m.t.size());
  removeDegenerate(m);  // the points no face uses any more
  replace(m);
  return gone;
}

// ---- masks ---------------------------------------------------------------------------------------

// `value` gives each shown point its new mask; all are read before any is written.
template <class F>
void Session::Impl::remask(F&& value) {
  std::vector<float> to = tp.mask;
  parallelFor(tp.v.size(), 20000, [&](std::size_t a, std::size_t b) {
    std::vector<int> ring;
    for (std::size_t p = a; p < b; ++p)
      if (visible(int(p))) to[p] = std::clamp(value(int(p), ring), 0.0f, 1.0f);
  });
  edit([&] {
    for (std::size_t p = 0; p < to.size(); ++p)
      if (to[p] != tp.mask[p]) {
        saveVert(int(p));
        tp.mask[p] = to[p];
        for (int f : tp.fan(int(p))) touch(faceLeaf[std::size_t(f)]);
      }
  });
}

void Session::maskArea(const ScreenArea& area, float value) {
  endStroke();
  Impl& d = *d_;
  d.remask([&](int p, std::vector<int>&) {
    return takes(area, d.tp.v[std::size_t(p)], d.n[std::size_t(p)]) ? value : d.tp.mask[std::size_t(p)];
  });
}

void Session::growMask() {
  endStroke();
  Impl& d = *d_;
  d.remask([&](int p, std::vector<int>& ring) {
    d.tp.ring(p, ring);
    float m = d.tp.mask[std::size_t(p)];
    for (int q : ring) m = std::max(m, d.tp.mask[std::size_t(q)]);
    return m;
  });
}

void Session::shrinkMask() {
  endStroke();
  Impl& d = *d_;
  d.remask([&](int p, std::vector<int>& ring) {
    d.tp.ring(p, ring);
    float m = d.tp.mask[std::size_t(p)];
    for (int q : ring) m = std::min(m, d.tp.mask[std::size_t(q)]);
    return m;
  });
}

// How far the neighbours' middle stands above each point, against their distance: above 0 in a hollow,
// below on a bump. `strong` is what only one point in twenty goes beyond.
std::vector<float> Session::Impl::hollowness(float& strong, bool hollowsOnly) const {
  std::vector<float> c(tp.v.size(), 0);
  parallelFor(tp.v.size(), 10000, [&](std::size_t a, std::size_t b) {
    std::vector<int> ring;
    for (std::size_t p = a; p < b; ++p) {
      if (!visible(int(p))) continue;
      tp.ring(int(p), ring);
      V3 middle;
      float far = 0;
      for (int q : ring) middle += tp.v[std::size_t(q)], far += (tp.v[std::size_t(q)] - tp.v[p]).length();
      if (ring.empty() || far <= 0) continue;
      const float count = float(ring.size());
      c[p] = (middle / count - tp.v[p]).dot(n[p]) / (far / count);
    }
  });
  std::vector<float> some;
  for (float x : c) {
    const float y = hollowsOnly ? x : std::abs(x);
    if (y > 1e-3f) some.push_back(y);
  }
  strong = 1;
  if (!some.empty()) {
    const auto at = some.begin() + std::ptrdiff_t((some.size() - 1) * 95 / 100);
    std::nth_element(some.begin(), at, some.end());
    strong = *at;
  }
  return c;
}

void Session::maskByCavity() {
  endStroke();
  float strong = 1;
  const std::vector<float> c = d_->hollowness(strong, true);
  d_->remask([&](int p, std::vector<int>&) { return c[std::size_t(p)] > 1e-3f ? c[std::size_t(p)] / strong : 0.0f; });
}

void Session::maskBySmoothness() {
  endStroke();
  float strong = 1;
  const std::vector<float> c = d_->hollowness(strong, false);
  d_->remask([&](int p, std::vector<int>&) { return 1 - std::abs(c[std::size_t(p)]) / strong; });
}

void Session::maskByLines(bool border, bool groups, bool creases) {
  endStroke();
  Impl& d = *d_;
  d.remask([&](int p, std::vector<int>&) {
    const float was = d.tp.mask[std::size_t(p)];
    int group = -1, on[2];
    for (int f : d.tp.fan(p)) {
      if (groups) {
        if (group >= 0 && int(d.tp.group[std::size_t(f)]) != group) return 1.0f;
        group = d.tp.group[std::size_t(f)];
      }
      const Tri& t = d.tp.t[std::size_t(f)];
      for (int k = 0; k < 3; ++k) {
        if (t[k] != p && t[(k + 1) % 3] != p) continue;
        if (creases && d.tp.creased(f, k)) return 1.0f;
        if (border && d.tp.facesOn(t[k], t[(k + 1) % 3], on) == 1) return 1.0f;
      }
    }
    return was;
  });
}

// ---- polygroups ----------------------------------------------------------------------------------

int Session::groupOf(int face) const {
  return face >= 0 && std::size_t(face) < d_->tp.t.size() ? int(d_->tp.group[std::size_t(face)]) : 0;
}

void Session::Impl::regroup(const std::vector<int>& faces, const std::vector<std::uint16_t>& to) {
  edit([&] {
    for (std::size_t i = 0; i < faces.size(); ++i)
      if (tp.group[std::size_t(faces[i])] != to[i]) {
        face(faces[i]);
        tp.group[std::size_t(faces[i])] = to[i];
      }
  });
}

std::vector<int> Session::Impl::shownFaces() const {
  std::vector<int> out;
  out.reserve(tp.faces());
  for (std::size_t f = 0; f < tp.t.size(); ++f)
    if (tp.alive(int(f)) && !hidden[f]) out.push_back(int(f));
  return out;
}

int Session::groupMasked() {
  endStroke();
  Impl& d = *d_;
  std::vector<int> faces;
  for (int f : d.shownFaces()) {
    float m = 0;
    for (int p : d.tp.t[std::size_t(f)]) m += d.tp.mask[std::size_t(p)];
    if (m > 1.5f) faces.push_back(f);
  }
  if (faces.empty()) return 0;
  const int made = d.nextGroup();
  d.edit([&] {
    for (int f : faces) {
      d.face(f);
      d.tp.group[std::size_t(f)] = std::uint16_t(made);
      for (int p : d.tp.t[std::size_t(f)])
        if (d.tp.mask[std::size_t(p)] != 0) d.saveVert(p), d.tp.mask[std::size_t(p)] = 0;
    }
  });
  return made;
}

int Session::groupVisible() {
  endStroke();
  const std::vector<int> faces = d_->shownFaces();
  if (faces.empty()) return 0;
  const int made = d_->nextGroup();
  d_->regroup(faces, std::vector<std::uint16_t>(faces.size(), std::uint16_t(made)));
  return made;
}

// The shown faces in the parts `joined` makes of them: faces on one side belong together when it says
// so. Each part gets a group of its own, above those of the hidden faces. Returns how many.
template <class F>
int Session::Impl::groupAreas(F&& joined) {
  const std::vector<int> faces = shownFaces();
  std::vector<std::uint16_t> to(faces.size(), 0);
  std::vector<int> part(tp.t.size(), -1), todo;
  std::uint16_t base = 0;
  for (std::size_t f = 0; f < tp.t.size(); ++f)
    if (tp.alive(int(f)) && hidden[f]) base = std::max(base, tp.group[f]);
  int parts = 0;
  for (int first : faces) {
    if (part[std::size_t(first)] >= 0) continue;
    part[std::size_t(first)] = parts;
    todo.assign(1, first);
    while (!todo.empty()) {
      const int f = todo.back();
      todo.pop_back();
      const Tri& t = tp.t[std::size_t(f)];
      for (int k = 0; k < 3; ++k)
        for (int g : tp.fan(t[k])) {
          if (g == f || hidden[std::size_t(g)] || part[std::size_t(g)] >= 0 || !holds(tp.t[std::size_t(g)], t[(k + 1) % 3])) continue;
          if (!joined(f, k, g)) continue;
          part[std::size_t(g)] = parts;
          todo.push_back(g);
        }
    }
    ++parts;
  }
  for (std::size_t i = 0; i < faces.size(); ++i) to[i] = std::uint16_t(std::min(65535, base + 1 + part[std::size_t(faces[i])]));
  // The numbers above `base` mean other faces from now on, so the names they had go.
  auto names = groupNames;
  const std::size_t was_ = edits;
  groupNames.erase(groupNames.upper_bound(int(base)), groupNames.end());
  regroup(faces, to);
  renamed(std::move(names), was_);
  return parts;
}

int Session::autoGroups() {
  endStroke();
  return d_->groupAreas([](int, int, int) { return true; });
}

int Session::groupsByNormals(float angle) {
  endStroke();
  Impl& d = *d_;
  const float most = std::cos(std::clamp(angle, 0.0f, 180.0f) * 0.01745329f);
  return d.groupAreas([&](int f, int, int g) { return d.tp.normal(f).normalized().dot(d.tp.normal(g).normalized()) >= most; });
}

int Session::groupsByCreases() {
  endStroke();
  Impl& d = *d_;
  return d.groupAreas([&](int f, int k, int) { return !d.tp.creased(f, k); });
}

// Undo of the step just made brings back the names there were.
void Session::Impl::renamed(std::map<int, std::string> before, std::size_t editsBefore) {
  if (before != groupNames && edits != editsBefore && !undo.empty()) undo.back().names = std::make_shared<std::map<int, std::string>>(std::move(before));
}

std::array<float, 3> groupColour(int group) {
  std::array<float, 3> c{0.75f, 0.75f, 0.75f};
  if (group <= 0) return c;
  auto part = [](float x) { return x - std::floor(x); };
  const float hue = part(float(group) * 0.618034f), turn[3] = {0, 0.333f, 0.667f};
  for (int k = 0; k < 3; ++k) c[std::size_t(k)] = 0.75f + (std::clamp(std::abs(part(hue + turn[k]) * 6 - 3) - 1, 0.0f, 1.0f) - 0.75f) * 0.65f;
  return c;
}

std::vector<GroupInfo> Session::groups() const {
  const Impl& d = *d_;
  std::vector<std::size_t> all(65536, 0), shown(65536, 0);
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    if (d.tp.alive(int(f))) ++all[d.tp.group[f]], shown[d.tp.group[f]] += !d.hidden[f];
  std::vector<GroupInfo> out;
  for (int g = 0; g < 65536; ++g) {
    const auto name = d.groupNames.find(g);
    if (all[std::size_t(g)] || name != d.groupNames.end())
      out.push_back({g, name != d.groupNames.end() ? name->second : std::string(), all[std::size_t(g)], shown[std::size_t(g)]});
  }
  return out;
}

int Session::newGroup(const std::string& name) {
  const int g = d_->nextGroup();
  d_->groupNames[g] = name;
  if (!name.empty()) ++d_->edits;
  return g;
}

void Session::nameGroup(int group, const std::string& name) {
  if (group > 0 && group < 65536) d_->groupNames[group] = name, ++d_->edits;
}

bool Session::setGroups(const std::vector<std::uint16_t>& ofFinest, const std::map<int, std::string>& names) {
  endStroke();
  Impl& d = *d_;
  const int was = level();
  if (was < levels()) goTo(levels());
  std::vector<int> faces;
  faces.reserve(d.tp.faces());
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    if (d.tp.alive(int(f))) faces.push_back(int(f));
  if (faces.size() != ofFinest.size()) {
    if (was < level()) undo(), d.redo.clear();
    return false;
  }
  auto before = d.groupNames;
  const std::size_t was_ = d.edits;
  d.groupNames = names;
  d.regroup(faces, ofFinest);
  d.renamed(std::move(before), was_);
  if (was < levels()) goTo(was);
  return true;
}

std::size_t Session::mergeGroups(const std::vector<int>& from, int into) {
  endStroke();
  if (into <= 0 || into > 65535) return 0;
  Impl& d = *d_;
  std::vector<char> goes(65536, 0);
  for (int g : from)
    if (g >= 0 && g < 65536 && g != into) goes[std::size_t(g)] = 1;
  std::vector<int> faces;
  for (std::size_t f = 0; f < d.tp.t.size(); ++f)
    if (d.tp.alive(int(f)) && goes[d.tp.group[f]]) faces.push_back(int(f));
  auto names = d.groupNames;
  const std::size_t was_ = d.edits;
  for (int g : from)
    if (g != into) d.groupNames.erase(g);
  d.regroup(faces, std::vector<std::uint16_t>(faces.size(), std::uint16_t(into)));
  d.renamed(std::move(names), was_);
  return faces.size();
}

bool Session::showGroup(int group, bool on) {
  endStroke();
  Impl& d = *d_;
  return d.hideWhere([&](int f) { return int(d.tp.group[std::size_t(f)]) == group ? !on : bool(d.hidden[std::size_t(f)]); });
}

// ---- creases -------------------------------------------------------------------------------------

// `want(f, k, other)`: should side k of face f be creased? other: the face across it, or -1.
template <class F>
std::size_t Session::Impl::recrease(F&& want) {
  std::size_t changed = 0;
  edit([&] {
    for (int f : shownFaces()) {
      const Tri& t = tp.t[std::size_t(f)];
      std::uint8_t c = 0;
      for (int k = 0; k < 3; ++k) {
        int on[2] = {-1, -1};
        const int n = tp.facesOn(t[k], t[(k + 1) % 3], on);
        const int other = n == 2 ? (on[0] == f ? on[1] : on[0]) : -1;
        if (want(f, k, other)) c |= std::uint8_t(1 << k), changed += !tp.creased(f, k);
        else changed += tp.creased(f, k);
      }
      if (c == tp.crease[std::size_t(f)]) continue;
      face(f);
      tp.crease[std::size_t(f)] = c;
    }
  });
  return changed;
}

std::size_t Session::creaseByAngle(float angle) {
  endStroke();
  Impl& d = *d_;
  const float most = std::cos(std::clamp(angle, 0.0f, 180.0f) * 0.01745329f);
  return d.recrease([&](int f, int k, int g) {
    return d.tp.creased(f, k) || (g >= 0 && d.tp.normal(f).normalized().dot(d.tp.normal(g).normalized()) < most);
  });
}

std::size_t Session::creaseGroupBorders() {
  endStroke();
  Impl& d = *d_;
  return d.recrease([&](int f, int k, int g) { return d.tp.creased(f, k) || (g >= 0 && d.tp.group[std::size_t(f)] != d.tp.group[std::size_t(g)]); });
}

std::size_t Session::uncreaseAll() {
  endStroke();
  return d_->recrease([](int, int, int) { return false; });
}

}  // namespace ak::sculpt
