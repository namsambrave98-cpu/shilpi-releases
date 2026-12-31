// Splices: cover plates (77), end plate splice (14) and column splice (42).
#include "joint_helpers.hpp"
#include "registry.hpp"

#include <algorithm>
#include <cmath>

namespace ak::steel::joint {

namespace {
struct Node {
  End ea, eb;
  Vec3 at, x;  // the middle of the splice, and the direction from a into b
  bool ok = false;
};
Node nodeOf(const InputPart& a, const InputPart& b, JointOutput& out) {
  Node n;
  n.ea = endNear(a, b);
  n.eb = endNear(b, a);
  n.x = n.ea.toMain;
  if (std::fabs(a.frame.x.dot(b.frame.x)) < 0.999) {
    out.fail("A splice joins two parts in one straight line.");
    return n;
  }
  const Vec3 off = n.eb.point - n.ea.point;
  if ((off - n.x * off.dot(n.x)).length() > 5) out.problem("The two parts are not in line.");
  n.at = (n.ea.point + n.eb.point) * 0.5;
  n.ok = true;
  return n;
}

void solve77(JointContext& c, JointOutput& out) {
  const InputPart &a = c.in[0], &b = c.in[1];
  const Node nd = nodeOf(a, b, out);
  if (!nd.ok) return;
  const parts::Section& s = a.section;
  const parts::Section& s2 = b.section;
  if (s.shape != parts::Shape::I) return out.fail("This splice is for I sections.");
  if (std::fabs(s.h - s2.h) > 1 || std::fabs(s.b - s2.b) > 1) out.problem("The two sections differ: check the plates and add fillers.");
  Defaults d = defaultsFor(s.h);
  d.bolt = c.num("d", d.bolt);
  const double gap = c.num("gap", 6);
  const Vec3 x = nd.x, y = a.frame.y, z = a.frame.z;
  const Vec3 mid = nd.at;
  const std::string material = c.text("material", a.part.material);
  out.cuts.push_back({a.id, fitting(a, nd.ea, mid - x * (gap / 2), x, "fit")});
  out.cuts.push_back({b.id, fitting(b, nd.eb, mid + x * (gap / 2), x * -1.0, "fit")});
  const double e = c.num("edge", std::ceil(1.7 * (d.bolt + 2) / 5) * 5);
  const double px = c.num("pitchx", std::ceil(2.75 * d.bolt / 5) * 5);
  // Web plates both sides.
  const int webCols = std::max(1, int(c.num("webCols", 2))), webRows = std::max(2, int(c.num("webRows", std::max(2, d.rows))));
  const double webPitch = c.num("webPitch", d.pitch);
  const double webT = c.num("tw", stockPlate(std::max(8.0, s.tw / 2 + 2)));
  double webH = (webRows - 1) * webPitch + 2 * e;
  if (webH > clearWeb(s)) out.problem("The web plates are deeper than the flat of the web.");
  const double oneSide = e + (webCols - 1) * px + e;
  const double webL = 2 * oneSide + gap;
  std::vector<ObjectId> webPlates;
  for (int side : {1, -1}) {
    const Vec3 centre = mid + z * (side * (s.tw / 2 + webT / 2));
    webPlates.push_back(out.add(side > 0 ? "web.right" : "web.left", plate(centre, y, x, z * double(side), webH, webL, webT, material, "SPLICE_PLATE")));
  }
  for (int part = 0; part < 2; ++part) {
    const InputPart& p = part == 0 ? a : b;
    const double dir = part == 0 ? -1 : 1;
    const Vec3 origin = mid + x * (dir * (gap / 2 + e + (webCols - 1) * px / 2)) + y * ((webRows - 1) * webPitch / 2);
    const BoltData bd = boltsOf(c, d.bolt, p.id, webPlates, origin, y * -1.0, z, webRows, webPitch, webCols, px, s.tw + 2 * webT + 8);
    out.add(part == 0 ? "bolts.web.a" : "bolts.web.b", boltEntity(bd));
  }
  // Flange plates outside.
  const int flangeCols = std::max(1, int(c.num("flangeCols", s.h >= 400 ? 3 : 2)));
  const double flangeT = c.num("tf", stockPlate(std::max(10.0, s.tf)));
  // Two bolt lines as wide as usual, pulled in where the flange edge needs it.
  const double widest = std::floor((s.b - 3 * (d.bolt + 2)) / 5) * 5;
  const double clearOfWeb = s.tw + 2 * (boltSize(d.bolt).flats / 2 + 12);
  const double gauge = c.num("gauge", std::max(clearOfWeb, std::min(widest, std::round(s.b * 0.55 / 5) * 5)));
  const double flangeL = 2 * (e + (flangeCols - 1) * px + e) + gap;
  if ((s.b - gauge) / 2 < 1.5 * (d.bolt + 2)) out.problem("The flanges are narrow for two bolt lines.");
  for (int side : {1, -1}) {
    const std::string name = side > 0 ? "top" : "bottom";
    const Vec3 face = mid + y * (side * s.h / 2);
    const ObjectId id = out.add("flange." + name, plate(face + y * (side * flangeT / 2), x, z, y * double(side), flangeL, s.b, flangeT, material, "SPLICE_PLATE"));
    for (int part = 0; part < 2; ++part) {
      const InputPart& p = part == 0 ? a : b;
      const double dir = part == 0 ? -1 : 1;
      const Vec3 origin = face + x * (dir * (gap / 2 + e + (flangeCols - 1) * px / 2) - (flangeCols - 1) * px / 2) ;
      const BoltData bd = boltsOf(c, d.bolt, p.id, {id}, origin, x, y * double(side), flangeCols, px, 2, gauge, 2 * (std::max(flangeT, s.tf) + 8));
      out.add("bolts." + name + (part == 0 ? ".a" : ".b"), boltEntity(bd));
    }
  }
  checkBoltRules(d.bolt, e, px, "Splice plates", out);
}

// Two end plates face to face. The parts may run straight or meet at an angle (an apex): the
// plates then lie in the plane that halves it. With `haunched`, a haunch is added under each.
void joiningPlates(JointContext& c, JointOutput& out, bool haunched) {
  const InputPart &a = c.in[0], &b = c.in[1];
  const End ea = endNear(a, b), eb = endNear(b, a);
  const Vec3 na = unit(eb.toMain - ea.toMain, ea.toMain * -1.0);  // from the joint plane towards a
  const double cosine = -ea.toMain.dot(na);
  if (cosine < 0.5 || std::fabs(a.frame.z.dot(b.frame.z)) < 0.99 || std::fabs(b.frame.x.dot(a.frame.z)) > 0.02)
    return out.fail("The two parts must lie in one upright plane and meet at no more than 120 degrees from straight.");
  const bool straight = cosine > 0.9995;
  // Where the two axes meet.
  Vec3 node = (ea.point + eb.point) * 0.5;
  if (!straight) {
    const Vec3 u = ea.toMain, v = eb.toMain, w = ea.point - eb.point;
    const double k = u.dot(v), d = u.dot(w), e = v.dot(w);
    const double den = 1 - k * k;
    node = (ea.point + u * ((k * e - d) / den) + eb.point + v * ((e - k * d) / den)) * 0.5;
  } else {
    const Vec3 off = eb.point - ea.point;
    if ((off - ea.toMain * off.dot(ea.toMain)).length() > 5) out.problem("The two parts are not in line.");
  }
  const parts::Section& s = a.section;
  Defaults d = defaultsFor(s.h);
  d.bolt = c.num("d", d.bolt);
  const double tp = c.num("tp", stockPlate(std::max(d.endT, s.tf)));
  const Vec3 x = na * -1.0;  // through the plates from a into b
  Vec3 y = unit(a.frame.y - na * a.frame.y.dot(na), {0, 0, 1});
  if (haunched && y.z < 0) y = y * -1.0;
  const Vec3 z = unit(a.frame.z - na * a.frame.z.dot(na), a.frame.z);
  const std::string material = c.text("material", a.part.material);
  out.cuts.push_back({a.id, fitting(a, ea, node - x * tp, x, "fit")});
  out.cuts.push_back({b.id, fitting(b, eb, node + x * tp, x * -1.0, "fit")});
  const double half = s.h / 2 / cosine;  // half the section's height where the plane cuts it
  const double edge = c.num("edge", std::ceil(1.7 * (d.bolt + 2) / 5) * 5);
  const bool extended = c.text("type", "extended") == "extended";
  const double gauge = c.num("gauge", s.b >= 200 ? 100.0 : s.b >= 140 ? 80.0 : std::max(60.0, s.tw + boltSize(d.bolt).flats + 20));
  const double width = c.num("b", std::max(s.b, gauge + 2 * edge));
  // Haunches first: they set how far down the plates reach.
  double below = 0;
  if (haunched) {
    for (int part = 0; part < 2; ++part) {
      const InputPart& p = part == 0 ? a : b;
      const Vec3 n = part == 0 ? na : na * -1.0;
      const Vec3 along = (part == 0 ? ea : eb).toMain * -1.0;
      Vec3 ry = p.frame.y;
      if (ry.z < 0) ry = ry * -1.0;
      ry = unit(ry - along * ry.dot(along), {0, 0, 1});
      const Haunch h = haunchBelow(c, out, p, node + n * tp, n, along, ry, {}, part == 0 ? "a." : "b.");
      below = std::max(below, (h.below + h.flangeThickness) / cosine);
    }
  }
  // Rows and plate edges on whole 5 mm, so the shop sets them out without fractions.
  auto down5 = [](double v) { return std::floor(v / 5 + 1e-6) * 5; };
  auto up5 = [](double v) { return std::ceil(v / 5 - 1e-6) * 5; };
  const double top = up5(extended ? half + 2 * edge : half + 10);
  const double bottom = down5(haunched ? -half - below - 15 : extended ? -half - 2 * edge : -half - 10);
  const ObjectId pa = out.add("plate.a", plate(node - x * (tp / 2) + y * ((top + bottom) / 2), y, z, x, top - bottom, width, tp, material, "END_PLATE"));
  const ObjectId pb = out.add("plate.b", plate(node + x * (tp / 2) + y * ((top + bottom) / 2), y, z, x, top - bottom, width, tp, material, "END_PLATE"));
  std::vector<double> rows;
  const double inner = down5(half - s.tf / cosine - std::max(s.r1, 5.0) - edge);
  if (extended) rows.push_back(up5(half + edge));
  rows.push_back(inner);
  if (inner > 2.5 * d.bolt / 2) rows.push_back(-inner);
  if (haunched) {
    const double lowest = up5(-half - below + edge + 15);
    if (lowest < -half - 1.5 * d.bolt) rows.push_back(lowest);
  } else if (extended) {
    rows.push_back(-up5(half + edge));
  }
  int i = 0;
  for (double r : rows) {
    const BoltData bd = boltsOf(c, d.bolt, pa, {pb}, node + y * r, y * -1.0, x, 1, 0, 2, gauge, 2 * tp + 8);
    out.add("bolts." + std::to_string(++i), boltEntity(bd));
  }
  const double weld = c.num("weld", filletFor(s.tw, tp));
  for (int part = 0; part < 2; ++part) {
    const InputPart& p = part == 0 ? a : b;
    const Vec3 base = node + x * ((part == 0 ? -1.0 : 1.0) * tp);
    const double web = half - s.tf / cosine;
    out.add(part == 0 ? "weld.a" : "weld.b",
            weldEntity(p.id, {part == 0 ? pa : pb}, weld,
                       {{base + y * half - z * (s.b / 2), base + y * half + z * (s.b / 2)},
                        {base - y * half - z * (s.b / 2), base - y * half + z * (s.b / 2)},
                        {base + z * (s.tw / 2) - y * web, base + z * (s.tw / 2) + y * web},
                        {base - z * (s.tw / 2) - y * web, base - z * (s.tw / 2) + y * web}}));
  }
}

void solve14(JointContext& c, JointOutput& out) { joiningPlates(c, out, false); }
void solve106(JointContext& c, JointOutput& out) { joiningPlates(c, out, true); }

std::vector<Field> spliceFields() {
  return {{"d", "Bolt size", "Bolts", "by beam depth"},        {"edge", "Edge distance", "Bolts", "by size"},
          {"pitchx", "Pitch along", "Bolts", "by size"},       {"gap", "Gap between parts", "Parts", "6"},
          {"gauge", "Flange bolt gauge", "Bolts", "by width"}, {"standard", "Bolt standard", "Bolts", "IS1364-8.8"},
          {"material", "Material", "Plates", "as the parts"}};
}
}  // namespace

void addSpliceComponents(std::vector<ComponentDef>& all) {
  std::vector<Field> f77 = spliceFields();
  f77.insert(f77.end(), {{"tw", "Web plate thickness", "Plates", "by web"}, {"tf", "Flange plate thickness", "Plates", "by flange"},
                         {"webCols", "Web columns each side", "Bolts", "2"}, {"webRows", "Web rows", "Bolts", "by depth"},
                         {"webPitch", "Web row pitch", "Bolts", "by depth"}, {"flangeCols", "Flange columns each side", "Bolts", "by depth"}});
  all.push_back({77, "Splice", "Splices", "the first part, then the second", 1, 1, false, f77, &solve77});
  std::vector<Field> f14 = spliceFields();
  f14.insert(f14.end(), {{"tp", "Plate thickness", "Plates", "by flange"}, {"type", "Plate type", "Plates", "extended", {"extended", "flush"}},
                         {"b", "Plate width", "Plates", "section width"}, {"weld", "Weld size", "Welds", "by thickness"}});
  all.push_back({14, "Joining plates", "Splices", "the first part, then the second", 1, 1, false, f14, &solve14});
  std::vector<Field> f106 = f14;
  f106.insert(f106.end(), {{"length", "Haunch length", "Haunch", "1.5 x depth"}, {"depth", "Haunch depth", "Haunch", "rafter depth"}});
  all.push_back({106, "Haunch at apex", "Moment", "the first rafter, then the second", 1, 1, false, f106, &solve106});
  all.push_back({42, "Column splice", "Splices", "the lower column, then the upper", 1, 1, false, f77, &solve77});
}

}  // namespace ak::steel::joint
