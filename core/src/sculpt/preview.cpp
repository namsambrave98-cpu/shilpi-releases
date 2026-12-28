// The pictures on the brush palette: each brush is really used on a small patch, and the result is
// drawn here without the graphics card.
#include <akriti/sculpt/session.hpp>

#include <algorithm>
#include <cmath>

namespace ak::sculpt {
namespace {

// A square patch, flat or with low bumps for the brushes that level or gather what is there.
TriMesh patch(int n, float bumps) {
  TriMesh m;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) {
      const float x = -1 + 2 * float(i) / float(n), y = -1 + 2 * float(j) / float(n);
      const float z = bumps * (std::sin(x * 9.0f + 1.0f) * std::cos(y * 8.0f) + 0.5f * std::sin((x + y) * 15.0f));
      m.v.push_back({x, y, z});
    }
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const int a = j * (n + 1) + i, b = a + 1, c = a + n + 2, d = a + n + 1;
      m.t.push_back({a, b, c}), m.t.push_back({a, c, d});
    }
  return m;
}

// The patch each picture starts from: what shows the brush off best.
TriMesh ground(Brush b) {
  const bool rough = b == Brush::Smooth || b == Brush::Flatten || b == Brush::HPolish || b == Brush::TrimDynamic || b == Brush::Nudge || b == Brush::Pinch;
  TriMesh m = patch(b == Brush::Relax ? 18 : 64, rough ? 0.035f : 0.0f);
  auto bell = [](float d2, float wide) { return std::exp(-d2 / (wide * wide)); };
  for (auto& p : m.v) {
    if (b == Brush::Scrape) p.z += 0.42f * bell(p.x * p.x + p.y * p.y, 0.45f);
    if (b == Brush::Fill) p.z -= 0.42f * bell(p.x * p.x + p.y * p.y, 0.45f);
    if (b == Brush::ScrapePlanes) p.z += 0.45f * bell(p.y * p.y, 0.3f);
    if (b == Brush::Inflate) p.z += 0.22f * bell(p.y * p.y, 0.16f);  // a ridge to swell
    if (b == Brush::Twist) p.z += 0.28f * bell(p.y * p.y, 0.14f);
    if (b == Brush::Magnify) p.z += 0.05f * std::sin(p.x * 14) * std::sin(p.y * 14);
    if (b == Brush::Relax) {  // unevenly spaced, so that there is something to even out
      const float x = p.x, y = p.y;
      if (std::abs(x) < 0.98f && std::abs(y) < 0.98f) p.x += 0.042f * std::sin(y * 41 + x * 13), p.y += 0.042f * std::sin(x * 37 - y * 17);
    }
  }
  if (b == Brush::MoveTopological) {  // cut along the middle: one half is pulled, the other stays
    std::erase_if(m.t, [&](const Tri& t) {
      const float y = (m.v[std::size_t(t[0])].y + m.v[std::size_t(t[1])].y + m.v[std::size_t(t[2])].y) / 3;
      return std::abs(y) < 0.04f;
    });
  }
  return m;
}

// `start`: the form before the stroke.
TriMesh stroke(Brush b, TriMesh* start = nullptr) {
  Session s(ground(b));
  if (b == Brush::Morph) {  // a flat target, noise over it, and a stroke that brushes the noise away
    s.storeMorph();
    FormChange c;
    c.form = Form::Noise, c.amount = 0.8f, c.size = 0.28f;
    s.deform(c);
  }
  BrushSettings bs;
  bs.brush = b;
  bs.radius = 0.36f;
  bs.intensity = b == Brush::Standard || b == Brush::Inflate ? 0.55f : b == Brush::Clay || b == Brush::ClayBuildup ? 0.6f : 0.75f;
  if (b == Brush::DamStandard || b == Brush::Crease) bs.radius = 0.3f, bs.intensity = 0.8f;
  Detail detail;
  if (b == Brush::SnakeHook) detail.on = true, detail.edge = 0.055f, bs.radius = 0.42f, bs.intensity = 1;
  if (b == Brush::Move) bs.radius = 0.75f, bs.intensity = 1;
  if (b == Brush::ElasticMove) bs.radius = 0.38f, bs.intensity = 1;
  if (b == Brush::MoveTopological) bs.radius = 0.75f, bs.intensity = 1;
  if (b == Brush::Twist) bs.radius = 0.8f, bs.intensity = 1;
  if (b == Brush::Blob) bs.radius = 0.5f, bs.intensity = 1;
  if (b == Brush::Inflate) bs.radius = 0.55f, bs.intensity = 1;
  if (b == Brush::Magnify || b == Brush::Relax) bs.radius = 0.6f, bs.intensity = 1;
  if (b == Brush::ScrapePlanes) bs.radius = 0.5f, bs.intensity = 1;
  if (b == Brush::Scrape || b == Brush::Fill) bs.radius = 0.55f, bs.intensity = 1;
  if (b == Brush::ClayStrips) bs.radius = 0.27f, bs.intensity = 0.7f;
  if (b == Brush::Morph) bs.radius = 0.4f, bs.intensity = 1;
  if (start) *start = s.mesh();
  auto surface = [&](float x, float y, Hit& h) { return s.raycast({x, y, 10}, {0, 0, -1}, h); };
  // The levelling brushes go over their path a few times, so that the difference shows.
  const int passes = b == Brush::Smooth || b == Brush::Flatten || b == Brush::HPolish ? 4 : 1;
  if (passes > 1) bs.intensity = 1, bs.radius = 0.45f;
  s.beginStroke(bs, {}, detail);
  Dab d;
  d.view = {0, 0, 1};
  d.up = {0, 1, 0};
  Hit h;
  if (grabs(b)) {
    const float y = b == Brush::MoveTopological ? -0.12f : 0.0f;
    if (surface(0, y, h)) {
      d.centre = h.point;
      d.drag = {0, 0, 0};
      s.dab(d);
      d.drag = b == Brush::Twist ? V3{0.55f, 0, 0} : V3{0.15f, 0.2f, 0.6f};
      s.dab(d);
    }
  } else if (b == Brush::SnakeHook) {
    if (surface(-0.15f, -0.2f, h)) {
      V3 c = h.point;
      for (int i = 0; i < 24; ++i) {
        const float t = float(i) / 24;
        d.centre = c;
        d.drag = {0.012f + 0.035f * t, 0.012f, 0.055f - 0.04f * t};
        s.dab(d);
        c += d.drag;
      }
    }
  } else if (b == Brush::Blob || b == Brush::Inflate || b == Brush::Magnify || b == Brush::Relax) {
    if (surface(0, 0, h)) {
      d.centre = h.point;
      for (int i = 0; i < (b == Brush::Blob ? 5 : b == Brush::Inflate ? 4 : 3); ++i) s.dab(d);
    }
  } else {
    const int steps = 16;
    for (int i = 0; i <= steps * passes; ++i) {
      const float t = float(i % (steps + 1)) / steps;
      const float x = -0.62f + 1.24f * t;
      const float y = b == Brush::ScrapePlanes || b == Brush::Scrape || b == Brush::Fill ? 0.0f : 0.24f * std::sin((t - 0.5f) * 4.2f);
      if (b == Brush::ClayStrips && i % 2) continue;
      if (!surface(x, y, h)) continue;
      d.centre = h.point;
      d.drag = {1.24f / steps, 0.06f, 0};
      s.dab(d);
    }
  }
  s.endStroke();
  return s.mesh();
}

}  // namespace

namespace {

// Seen from the front and above. `tint`: per point 0..1, how much of the stroke's colour it takes, for an
// icon; null for the red clay picture.
std::vector<std::uint8_t> drawStroke(Brush b, const TriMesh& m, int size, const std::vector<float>* tint, const std::vector<V3>* seat) {
  const auto normals = vertexNormals(m);
  const int big = size * 2;  // drawn twice as large and shrunk, for smooth edges
  std::vector<float> depth(std::size_t(big) * std::size_t(big), -1e30f);
  std::vector<V3> colour(depth.size());
  std::vector<char> covered(depth.size(), 0);
  // Seen from the front and above.
  const float tilt = 0.72f, c = std::cos(tilt), sn = std::sin(tilt);
  const float scale = float(big) * 0.47f;
  auto project = [&](const V3& p) { return V3{float(big) / 2 + p.x * scale, float(big) * 0.58f - (p.y * c + p.z * sn) * scale, p.z * c - p.y * sn}; };
  auto turned = [&](const V3& n) { return V3{n.x, n.y * c + n.z * sn, n.z * c - n.y * sn}; };
  const V3 key = V3{-0.45f, 0.6f, 0.66f}.normalized(), fill = V3{0.7f, -0.15f, 0.5f}.normalized(), half = (key + V3{0, 0, 1}).normalized();
  for (const Tri& f : m.t) {
    const V3 p[3] = {project(m.v[std::size_t(f[0])]), project(m.v[std::size_t(f[1])]), project(m.v[std::size_t(f[2])])};
    const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    if (std::abs(area) < 1e-6f) continue;
    const int x0 = std::max(0, int(std::floor(std::min({p[0].x, p[1].x, p[2].x})))), x1 = std::min(big - 1, int(std::ceil(std::max({p[0].x, p[1].x, p[2].x}))));
    const int y0 = std::max(0, int(std::floor(std::min({p[0].y, p[1].y, p[2].y})))), y1 = std::min(big - 1, int(std::ceil(std::max({p[0].y, p[1].y, p[2].y}))));
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        const float px = float(x) + 0.5f, py = float(y) + 0.5f;
        float w[3];
        for (int k = 0; k < 3; ++k) {
          const V3 &a = p[(k + 1) % 3], &e = p[(k + 2) % 3];
          w[k] = ((a.x - px) * (e.y - py) - (a.y - py) * (e.x - px)) / area;
        }
        if (w[0] < -1e-4f || w[1] < -1e-4f || w[2] < -1e-4f) continue;
        const float z = w[0] * p[0].z + w[1] * p[1].z + w[2] * p[2].z;
        const std::size_t i = std::size_t(y) * std::size_t(big) + std::size_t(x);
        if (z <= depth[i]) continue;
        if (seat) {  // an icon's form is round: cut by where the pixel lay before the stroke
          const V3 was = (*seat)[std::size_t(f[0])] * w[0] + (*seat)[std::size_t(f[1])] * w[1] + (*seat)[std::size_t(f[2])] * w[2];
          if (was.x * was.x + was.y * was.y > 0.99f && !(b == Brush::SnakeHook && was.z > 0.05f)) continue;
        }
        depth[i] = z;
        covered[i] = 1;
        V3 n = turned((normals[std::size_t(f[0])] * w[0] + normals[std::size_t(f[1])] * w[1] + normals[std::size_t(f[2])] * w[2]).normalized());
        if (n.z < 0) n = -n;
        const float wrap = std::max(0.0f, (n.dot(key) + 0.35f) / 1.35f);
        V3 col = V3{0.62f, 0.20f, 0.13f} * (0.14f + 0.82f * wrap + 0.16f * std::max(0.0f, n.dot(fill)));
        col += V3{0.42f, 0.30f, 0.24f} * std::pow(std::max(0.0f, n.dot(half)), 24.0f);
        // Relax shows the faces: every side of a triangle but the one that halves its square.
        bool line = false;
        if (b == Brush::Relax)
          for (int k = 0; k < 3; ++k) {
            const float dx = p[(k + 2) % 3].x - p[(k + 1) % 3].x, dy = p[(k + 2) % 3].y - p[(k + 1) % 3].y;
            const bool halves = std::abs(f[(k + 2) % 3] - f[(k + 1) % 3]) == 20;  // the patch is 18 squares across
            if (!halves && w[k] * std::abs(area) < float(big) * 0.005f * std::hypot(dx, dy)) line = true;
          }
        const float held = w[0] * m.maskAt(std::size_t(f[0])) + w[1] * m.maskAt(std::size_t(f[1])) + w[2] * m.maskAt(std::size_t(f[2]));
        if (m.groupAt(std::size_t(&f - m.t.data()))) col = col * 0.35f + V3{0.20f, 0.55f, 0.75f} * (0.3f + 0.6f * wrap);
        if (tint) {
          const float t = w[0] * (*tint)[std::size_t(f[0])] + w[1] * (*tint)[std::size_t(f[1])] + w[2] * (*tint)[std::size_t(f[2])];
          const auto k = brushKindColour(brushKind(b));
          const float light = 0.22f + 0.78f * wrap + 0.12f * std::max(0.0f, n.dot(fill));
          const V3 clay = V3{0.66f, 0.65f, 0.64f}, ink = V3{float(k[0]), float(k[1]), float(k[2])} / 255.0f;
          col = (clay + (ink - clay) * std::clamp(t, 0.0f, 1.0f)) * light + V3{0.18f, 0.18f, 0.18f} * std::pow(std::max(0.0f, n.dot(half)), 24.0f);
          colour[i] = line ? col * 0.4f : col;
        } else {
          colour[i] = line ? col * 0.35f : col * (1 - 0.75f * std::clamp(held, 0.0f, 1.0f));
        }
      }
  }
  std::vector<std::uint8_t> out(std::size_t(size) * std::size_t(size) * 4, 0);
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      V3 sum;
      int n = 0;
      for (int k = 0; k < 4; ++k) {
        const std::size_t i = std::size_t(y * 2 + k / 2) * std::size_t(big) + std::size_t(x * 2 + k % 2);
        if (covered[i]) sum += colour[i], ++n;
      }
      if (!n) continue;
      std::uint8_t* to = out.data() + (std::size_t(y) * std::size_t(size) + std::size_t(x)) * 4;
      for (int a = 0; a < 3; ++a) to[a] = std::uint8_t(std::clamp(sum[a] / float(n), 0.0f, 1.0f) * 255);
      to[3] = std::uint8_t(n * 255 / 4);
    }
  return out;
}

}  // namespace

std::vector<std::uint8_t> brushPicture(Brush b, int size) { return drawStroke(b, stroke(b), size, nullptr, nullptr); }

std::vector<std::uint8_t> brushIcon(Brush b, int size) {
  TriMesh start;
  const TriMesh m = stroke(b, &start);
  std::vector<float> tint(m.v.size(), 0);
  const bool same = m.v.size() == start.v.size() && b != Brush::SnakeHook;
  float most = 0;
  for (std::size_t i = 0; i < m.v.size(); ++i) {
    if (b == Brush::Mask) tint[i] = m.maskAt(i);
    else if (same) tint[i] = (m.v[i] - start.v[i]).length();
    else tint[i] = std::max(0.0f, m.v[i].z);
    most = std::max(most, tint[i]);
  }
  if (b == Brush::PaintGroup)
    for (std::size_t f = 0; f < m.t.size(); ++f)
      if (m.groupAt(f))
        for (int p : m.t[f]) tint[std::size_t(p)] = most = 1;
  if (most > 0) {
    // The elastic pull moves everything a little: only the larger share is marked.
    const float from = b == Brush::ElasticMove ? 0.3f : 0.0f;
    for (float& t : tint) t = std::clamp((t / most - from) / 0.3f, 0.0f, 1.0f);
  }
  return drawStroke(b, m, size, &tint, same ? &start.v : &m.v);
}

const std::vector<BrushFamily>& brushFamilies() {
  static const std::vector<BrushFamily> all{
      {"Standard", {Brush::Standard, Brush::Layer}},
      {"Clay", {Brush::Clay, Brush::ClayBuildup, Brush::ClayStrips}},
      {"Inflate", {Brush::Inflate, Brush::Blob}},
      {"Crease", {Brush::Crease, Brush::DamStandard, Brush::Pinch, Brush::Magnify}},
      {"Flatten", {Brush::Flatten, Brush::HPolish, Brush::TrimDynamic}},
      {"Scrape", {Brush::Scrape, Brush::Fill, Brush::ScrapePlanes}},
      {"Smooth", {Brush::Smooth, Brush::Relax, Brush::Morph}},
      {"Move", {Brush::Move, Brush::ElasticMove, Brush::MoveTopological}},
      {"Pull", {Brush::SnakeHook, Brush::Nudge, Brush::Twist}},
      {"Mask", {Brush::Mask}},
      {"Polygroups", {Brush::PaintGroup}},
  };
  return all;
}

BrushKind brushKind(Brush b) {
  switch (b) {
    case Brush::Flatten: case Brush::HPolish: case Brush::TrimDynamic: case Brush::Scrape: case Brush::Fill:
    case Brush::ScrapePlanes: case Brush::Smooth: case Brush::Relax: case Brush::Morph: return BrushKind::Level;
    case Brush::Move: case Brush::ElasticMove: case Brush::MoveTopological: case Brush::SnakeHook: case Brush::Nudge:
    case Brush::Twist: return BrushKind::Move;
    case Brush::Mask: case Brush::PaintGroup: return BrushKind::Mask;
    default: return BrushKind::Add;
  }
}
std::array<std::uint8_t, 3> brushKindColour(BrushKind k) {
  static const std::array<std::uint8_t, 3> c[] = {{64, 140, 240}, {235, 105, 45}, {235, 190, 40}, {160, 100, 225}};
  return c[std::size_t(k)];
}


}  // namespace ak::sculpt
