// Gussets for braces: bolted (11), welded (10) and slotted tube (20).
#include "joint_helpers.hpp"
#include "registry.hpp"

#include <algorithm>
#include <cmath>

namespace ak::steel::joint {

namespace {
struct P {
  double u, v;
};
// The convex hull of points in the plate's plane.
std::vector<P> hull(std::vector<P> pts) {
  std::sort(pts.begin(), pts.end(), [](const P& a, const P& b) { return a.u < b.u || (a.u == b.u && a.v < b.v); });
  auto cross = [](const P& o, const P& a, const P& b) { return (a.u - o.u) * (b.v - o.v) - (a.v - o.v) * (b.u - o.u); };
  std::vector<P> h(2 * pts.size());
  std::size_t k = 0;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 1) --k;
    h[k++] = pts[i];
  }
  for (std::size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
    while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 1) --k;
    h[k++] = pts[i];
  }
  h.resize(k > 0 ? k - 1 : 0);
  return h;
}

void gusset(JointContext& c, JointOutput& out, int kind) {
  const InputPart& main = c.in[0];
  if (c.in.size() < 2) return out.fail("Pick at least one brace.");
  const parts::Section& m = main.section;
  struct Brace {
    const InputPart* p;
    End e;
    Vec3 dir;       // from the node out along the brace
    double start;   // from the node to the brace's cut end
  };
  std::vector<Brace> braces;
  const End e0 = endNear(c.in[1], main);
  // The node: where the first brace's axis comes closest to the main part's axis.
  const Vec3 d1 = main.frame.x, d2 = e0.toMain;
  const Vec3 w0 = main.frame.origin - e0.point;
  const double bb = d1.dot(d2), dd = d1.dot(w0), ee = d2.dot(w0), den = 1 - bb * bb;
  if (den < 0.01) return out.fail("The brace runs along the main part.");
  const double tMain = (bb * ee - dd) / den;
  const Vec3 node = main.frame.origin + d1 * tMain;
  Vec3 normal = unit(main.frame.x.cross(e0.toMain), main.frame.z);
  if (normal.dot(main.frame.z) < 0 && std::fabs(normal.dot(main.frame.z)) > 0.5) normal = normal * -1.0;
  // Which face of the main part the braces reach: the flange or the web.
  Vec3 towards = e0.toMain * -1.0 - main.frame.x * (e0.toMain * -1.0).dot(main.frame.x);
  towards = unit(towards, main.frame.y);
  towards = unit(towards - normal * towards.dot(normal), main.frame.y);
  const double faceDist = std::fabs(towards.dot(main.frame.y)) >= std::fabs(towards.dot(main.frame.z))
                              ? m.h / 2
                              : (m.shape == parts::Shape::I ? m.tw / 2 : m.b / 2);
  const double clear = c.num("clearance", 20);
  const double plateT = c.num("tp", stockPlate(10));
  const double bolt = c.num("d", 16);
  const double e1 = c.num("e1", std::ceil(2 * bolt / 5) * 5), pitch = c.num("pitch", std::ceil(3 * bolt / 5) * 5);
  const std::string material = c.text("material", main.part.material);

  for (std::size_t i = 1; i < c.in.size(); ++i) {
    const InputPart& br = c.in[i];
    Brace b;
    b.p = &br;
    b.e = endNear(br, main);
    b.dir = b.e.toMain * -1.0;
    const double cosFace = b.dir.dot(towards);
    if (cosFace < 0.15) {
      out.problem("A brace runs almost along the main part.");
    }
    const double half = std::max(br.section.h, br.section.b) / 2;
    const double sinFace = std::sqrt(std::max(0.0, 1 - cosFace * cosFace));
    b.start = (faceDist + clear + half * sinFace) / std::max(cosFace, 0.2);
    braces.push_back(b);
  }
  // Braces clear of each other too.
  for (std::size_t i = 0; i < braces.size(); ++i)
    for (std::size_t j = 0; j < braces.size(); ++j) {
      if (i == j) continue;
      const double cosA = braces[i].dir.dot(braces[j].dir);
      if (cosA < 0.2) continue;
      const double a = std::acos(std::clamp(cosA, -1.0, 1.0));
      const double hi = std::max(braces[i].p->section.h, braces[i].p->section.b) / 2, hj = std::max(braces[j].p->section.h, braces[j].p->section.b) / 2;
      if (a > 0.05) braces[i].start = std::max(braces[i].start, (hj + clear / 2) / std::sin(a) + hi / std::tan(a));
    }

  // The plate touches the braces' flat legs; a tube is slotted over it.
  const InputPart& first = *braces.front().p;
  const bool tube = first.section.shape == parts::Shape::Pipe || first.section.shape == parts::Shape::Box || first.section.shape == parts::Shape::Rod;
  double offset = 0;
  if (!tube) {
    // The leg's outer face, along the plate's normal from the brace's axis.
    const parts::Section& sec = first.section;
    const double ny = normal.dot(first.frame.y), nz = normal.dot(first.frame.z);
    const bool acrossZ = std::fabs(nz) >= std::fabs(ny);
    const double legFace = (acrossZ ? -sec.b / 2 : -sec.h / 2) * ((acrossZ ? nz : ny) > 0 ? 1 : -1);
    offset = legFace + (legFace < 0 ? -plateT / 2 : plateT / 2) + normal.dot(braces.front().e.point - node);
  } else {
    offset = normal.dot(braces.front().e.point - node);
  }
  const Vec3 origin = node + normal * offset;
  const Vec3 u = main.frame.x, v = towards;
  auto to2 = [&](const Vec3& p) { return P{(p - origin).dot(u), (p - origin).dot(v)}; };
  std::vector<P> pts;
  std::vector<std::pair<std::size_t, BoltData>> bolts;
  std::vector<std::pair<Vec3, Vec3>> welds;
  int i = 0;
  for (auto& b : braces) {
    const InputPart& br = *b.p;
    const parts::Section& s = br.section;
    const Vec3 across = unit(normal.cross(b.dir), v);
    const Vec3 cutAt = node + b.dir * b.start;
    out.cuts.push_back({br.id, fitting(br, b.e, cutAt, b.dir * -1.0, std::to_string(i) + ".fit")});
    double width, length;
    if (kind == 11 && !tube) {
      const int n = int(c.num("bolts", std::max(s.h, s.b) <= 75 ? 2 : 3));
      length = e1 + (n - 1) * pitch + e1;
      width = std::max(s.h, s.b) + 2 * 15;
      // Gauge line on the leg that lies on the plate: from the heel of an angle.
      double gaugeOff = 0;
      if (s.shape == parts::Shape::Angle) {
        const bool alongH = std::fabs(across.dot(br.frame.y)) > 0.5;
        const Vec3 legDir = alongH ? br.frame.y : br.frame.z;
        const double size = alongH ? s.h : s.b;
        gaugeOff = (-size / 2 + std::round(size * 0.57 / 5) * 5) * (legDir.dot(across) >= 0 ? 1 : -1);
      }
      const Vec3 firstBolt = cutAt + b.dir * e1 + across * gaugeOff;
      const Vec3 onPlate = firstBolt - normal * normal.dot(firstBolt - origin);
      BoltData bd = boltsOf(c, bolt, br.id, {}, onPlate - normal * (offset < normal.dot(b.e.point - node) ? -plateT / 2 : plateT / 2),
                            b.dir, normal * (offset < normal.dot(b.e.point - node) ? 1.0 : -1.0), n, pitch, 1, 0,
                            plateT + 2 * s.tw + 12);
      bolts.push_back({std::size_t(i), bd});
      for (double l : {0.0, length + 20})
        for (double w : {-width / 2, width / 2}) pts.push_back(to2(onPlate - b.dir * e1 + b.dir * l + across * w - across * gaugeOff));
      checkBoltRules(bolt, e1, pitch, "Gusset", out);
    } else {
      length = c.num("weldLength", std::max(150.0, std::ceil(2 * std::max(s.h, s.b) / 10) * 10));
      width = (tube ? std::max(s.h, s.b) + 50 : std::max(s.h, s.b) + 40);
      for (double l : {0.0, length + (tube ? 30 : 20)})
        for (double w : {-width / 2, width / 2}) pts.push_back(to2(cutAt - normal * normal.dot(cutAt - origin) + b.dir * l + across * w));
      const Vec3 base = cutAt - normal * normal.dot(cutAt - origin);
      if (tube) {
        // A slot down the tube's end for the plate.
        Cut slot;
        slot.key = std::to_string(i) + ".slot";
        slot.cut.kind = parts::Cut::Prism;
        slot.cut.dir = across;
        slot.cut.from = -s.h - 10, slot.cut.to = s.h + 10;
        const Vec3 o = base;
        slot.cut.outline = {o - b.dir * 5 - normal * (plateT / 2 + 1), o + b.dir * length - normal * (plateT / 2 + 1),
                            o + b.dir * length + normal * (plateT / 2 + 1), o - b.dir * 5 + normal * (plateT / 2 + 1)};
        out.cuts.push_back({br.id, slot});
      }
      for (double w : {-std::max(s.h, s.b) / 2, std::max(s.h, s.b) / 2})
        welds.push_back({base + across * w, base + across * w + b.dir * length});
    }
    ++i;
  }
  // The edge that sits on the main part.
  double uLo = 1e9, uHi = -1e9;
  for (auto& p : pts) uLo = std::min(uLo, p.u), uHi = std::max(uHi, p.u);
  if (braces.size() == 1) uLo -= 40, uHi += 40;
  uLo = std::floor(uLo / 5) * 5, uHi = std::ceil(uHi / 5) * 5;
  pts.push_back({uLo, faceDist}), pts.push_back({uHi, faceDist});
  // Keep everything on the braces' side of the face.
  for (auto& p : pts) p.v = std::max(p.v, faceDist);
  auto h = hull(pts);
  if (h.size() < 3) return out.fail("The gusset plate could not be drawn.");
  std::vector<Vec3> corners;
  for (auto& p : h) corners.push_back(origin + u * p.u + v * p.v);
  const ObjectId plateId = out.add("plate", plateFrom(corners, normal, plateT, material, "GUSSET"));
  for (auto& [bi, bd] : bolts) {
    bd.others = {plateId};
    out.add(std::to_string(bi) + ".bolts", boltEntity(bd));
  }
  if (!welds.empty()) {
    int k = 0;
    for (auto& b : braces) {
      out.add(std::to_string(k) + ".weld", weldEntity(b.p->id, {plateId}, c.num("braceWeld", 6), {welds[std::size_t(2 * k)], welds[std::size_t(2 * k + 1)]},
                                                        c.text("braceWeldAt", "workshop") == "site"));
      ++k;
    }
  }
  const double weld = c.num("weld", filletFor(plateT, faceDist > m.h / 2 - 1 ? m.tf : m.tw));
  out.add("weld", weldEntity(main.id, {plateId}, weld,
                             {{origin + u * uLo + v * faceDist + normal * (plateT / 2), origin + u * uHi + v * faceDist + normal * (plateT / 2)},
                              {origin + u * uLo + v * faceDist - normal * (plateT / 2), origin + u * uHi + v * faceDist - normal * (plateT / 2)}}));
}

void solve11(JointContext& c, JointOutput& out) { gusset(c, out, 11); }
void solve10(JointContext& c, JointOutput& out) { gusset(c, out, 10); }
}  // namespace

void addBraceComponents(std::vector<ComponentDef>& all) {
  const std::vector<Field> fields = {{"tp", "Gusset thickness", "Plates", "10"},          {"clearance", "Clearance", "Parts", "20"},
                                     {"d", "Bolt size", "Bolts", "16"},                  {"bolts", "Bolts per brace", "Bolts", "by size"},
                                     {"e1", "End distance", "Bolts", "2 d"},             {"pitch", "Bolt pitch", "Bolts", "3 d"},
                                     {"weldLength", "Weld length on brace", "Welds", "2 x depth"},
                                     {"weld", "Weld to main", "Welds", "by thickness"},  {"braceWeld", "Weld to brace", "Welds", "6"},
                                     {"standard", "Bolt standard", "Bolts", "IS1364-8.8"},
                                     {"material", "Material", "Plates", "as the main part"}};
  all.push_back({11, "Bolted gusset", "Bracing", "main part, then the braces", 1, 10, false, fields, &solve11});
  all.push_back({10, "Welded gusset", "Bracing", "main part, then the braces", 1, 10, false, fields, &solve10});
  all.push_back({20, "Tube gusset", "Bracing", "main part, then the tube braces", 1, 10, false, fields, &solve10});
}

}  // namespace ak::steel::joint
