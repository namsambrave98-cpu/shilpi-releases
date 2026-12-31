// Base plates (1004), cap plates (1002), stiffeners (1003) and haunches (40).
#include "joint_helpers.hpp"
#include "registry.hpp"

#include <algorithm>
#include <cmath>

namespace ak::steel::joint {

namespace {
void solve1004(JointContext& c, JointOutput& out) {
  const InputPart& col = c.in[0];
  const parts::Section& t = col.section;
  // The foot is the lower end.
  const Vec3 a = centreAt(col, 0), b = centreAt(col, col.length);
  End e;
  if (a.z <= b.z) e.which = 0, e.point = a, e.toMain = col.frame.x * -1.0;
  else e.which = 1, e.point = b, e.toMain = col.frame.x;
  const Vec3 up = e.toMain * -1.0;  // from the foot into the column
  if (std::fabs(up.z) < 0.5) out.problem("The column lies flat: check the base plate's direction.");
  const double tp = c.num("tp", t.h <= 200 ? 20 : t.h <= 300 ? 25 : 32);
  const double over = c.num("overhang", 100);
  const double L = c.num("l", std::round((t.h + 2 * over) / 10) * 10), B = c.num("b", std::round((t.b + 2 * over) / 10) * 10);
  const Vec3 y = unit(col.frame.y - up * col.frame.y.dot(up)), z = unit(up.cross(y));
  Entity pl = plate(e.point + up * (tp / 2), y, z, up, L, B, tp, c.text("material", col.part.material), "BASE_PLATE",
                    c.num("chamfer", 0));
  const ObjectId plateId = out.add("plate", pl);
  out.cuts.push_back({col.id, fitting(col, e, e.point + up * tp, up * -1.0, "fit")});
  const double d = c.num("d", t.h <= 200 ? 20 : 24);
  const double edge = c.num("edge", std::max(40.0, std::ceil(1.5 * (d + 6) / 5) * 5));
  const int count = int(c.num("anchors", 4));
  BoltData an;
  an.boltTo = plateId;
  an.standard = "ANCHOR-IS5624";
  an.origin = e.point + up * (tp / 2);
  an.xDir = y;
  an.normal = up * -1.0;  // the rod goes down into the concrete, the nut sits on the plate
  an.size = d;
  an.tolerance = c.num("tolerance", 6);
  an.shape = BoltData::List;
  an.dx.clear(), an.dy.clear();
  const double px = L / 2 - edge, py = B / 2 - edge;
  std::vector<std::pair<double, double>> at{{-px, -py}, {px, -py}, {px, py}, {-px, py}};
  if (count == 2) at = {{0, -py}, {0, py}};
  else if (count == 6) at.insert(at.end(), {{0, -py}, {0, py}});
  else if (count == 8) at.insert(at.end(), {{0, -py}, {0, py}, {-px, 0}, {px, 0}});
  // Positions are along x (up the section) and across.
  const Vec3 yy = an.normal.cross(an.xDir);
  for (auto& [u, v] : at) {
    const Vec3 p = y * u + z * v;
    an.dx.push_back(p.dot(an.xDir)), an.dy.push_back(p.dot(yy));
  }
  an.cutLength = tp + 12;
  an.washer1 = false, an.washer2 = true, an.site = true;
  out.add("anchors", boltEntity(an));
  if (px - t.h / 2 < boltSize(d).flats && py - t.b / 2 < boltSize(d).flats)
    out.problem("The anchors are too close to the column: make the plate larger.");
  if (edge < 1.5 * (d + 6)) checkBoltRules(d, edge, 0, "Base plate", out);
  const double weld = c.num("weld", filletFor(t.tw, tp));
  auto path = rectPath(e.point + up * tp, y, z, t.h, t.b);
  path.push_back({e.point + up * tp + z * (t.tw / 2) - y * (t.h / 2 - t.tf), e.point + up * tp + z * (t.tw / 2) + y * (t.h / 2 - t.tf)});
  path.push_back({e.point + up * tp - z * (t.tw / 2) - y * (t.h / 2 - t.tf), e.point + up * tp - z * (t.tw / 2) + y * (t.h / 2 - t.tf)});
  out.add("weld", weldEntity(col.id, {plateId}, weld, path));
}

// The end of a part nearest a picked point.
End endAt(const InputPart& p, const Vec3& q) {
  End e;
  if (projectOn(p, q) < p.length / 2) e.which = 0, e.point = centreAt(p, 0), e.toMain = p.frame.x * -1.0;
  else e.which = 1, e.point = centreAt(p, p.length), e.toMain = p.frame.x;
  return e;
}

void solve1002(JointContext& c, JointOutput& out) {
  const InputPart& part = c.in[0];
  const parts::Section& t = part.section;
  const Vec3 pick = c.joint.picks.empty() ? centreAt(part, part.length) : c.joint.picks.front();
  const End e = endAt(part, pick);
  const Vec3 n = e.toMain;
  const double tp = c.num("tp", stockPlate(std::max(10.0, t.tf)));
  const double over = c.num("overhang", 0);
  const Vec3 y = part.frame.y, z = part.frame.z;
  const ObjectId plateId = out.add("plate", plate(e.point - n * (tp / 2), y, z, n, t.h + 2 * over, t.b + 2 * over, tp,
                                                  c.text("material", part.part.material), "CAP_PLATE", c.num("chamfer", 0)));
  out.cuts.push_back({part.id, fitting(part, e, e.point - n * tp, n, "fit")});
  out.add("weld", weldEntity(part.id, {plateId}, c.num("weld", filletFor(t.tw, tp)), rectPath(e.point - n * tp, y, z, t.h, t.b)));
}

void solve1003(JointContext& c, JointOutput& out) {
  const InputPart& part = c.in[0];
  const parts::Section& t = part.section;
  if (t.shape != parts::Shape::I && t.shape != parts::Shape::Channel) return out.fail("Stiffeners go in I sections and channels.");
  const Vec3 pick = c.joint.picks.empty() ? centreAt(part, part.length / 2) : c.joint.picks.front();
  const double at = std::clamp(projectOn(part, pick), 0.0, part.length);
  const double tk = c.num("tp", stockPlate(std::max(8.0, 0.6 * t.tf)));
  const double chamfer = c.num("chamfer", std::max(t.r1 + 5, 20.0));
  const std::string side = c.text("side", "both");
  const int count = std::max(1, int(c.num("count", 1)));
  const double spacing = c.num("spacing", 100);
  const Vec3 x = part.frame.x, y = part.frame.y, z = part.frame.z;
  const double deep = t.h - t.tf - t.bottomThickness();
  for (int i = 0; i < count; ++i) {
    const double here = at + (i - (count - 1) / 2.0) * spacing;
    const Vec3 mid = centreAt(part, here) + y * ((t.bottomThickness() - t.tf) / 2);
    for (int s : {1, -1}) {
      if ((side == "right" && s < 0) || (side == "left" && s > 0)) continue;
      if (t.shape == parts::Shape::Channel && s < 0) continue;
      const double w = t.shape == parts::Shape::Channel ? t.b - t.tw - 3 : (t.b - t.tw) / 2 - 3;
      const double from = t.shape == parts::Shape::Channel ? -t.b / 2 + t.tw : t.tw / 2;
      const Vec3 centre = mid + z * (s * (from + w / 2));
      Entity st = plate(centre, y, z * double(s), x, deep, w, tk, c.text("material", part.part.material), "STIFFENER");
      st.as<PartData>()->chamfers = {chamfer, 0, 0, chamfer};
      const std::string key = std::to_string(i) + (s > 0 ? ".right" : ".left");
      const ObjectId id = out.add(key, st);
      const double zw = s * from;
      const Vec3 web = mid + z * zw;
      out.add(key + ".weld", weldEntity(part.id, {id}, c.num("weld", filletFor(tk, t.tw)),
                                        {{web - y * (deep / 2 - chamfer), web + y * (deep / 2 - chamfer)},
                                         {web + y * (deep / 2) + z * (s * chamfer), web + y * (deep / 2) + z * (s * w)},
                                         {web - y * (deep / 2) + z * (s * chamfer), web - y * (deep / 2) + z * (s * w)}}));
    }
  }
}

// 40: a rafter bolted to a column flange with an end plate and a haunch below it.
void solve40(JointContext& c, JointOutput& out) {
  const InputPart &col = c.in[0], &raf = c.in[1];
  const End e = endNear(raf, col);
  const Face f = faceTowards(col, raf, e, out);
  if (out.state == JointData::Failed) return;
  if (f.web) out.problem("The haunch is meant for the column's flange.");
  const parts::Section& t = raf.section;
  const Vec3 n = f.normal, up = f.up;
  const Vec3 along = e.toMain * -1.0;  // from the column along the rafter
  const double tp = c.num("tp", stockPlate(std::max(16.0, t.tf)));
  const double length = c.num("length", std::round(std::max(1.5 * t.h, 0.1 * raf.length) / 10) * 10);
  const double depth = c.num("depth", std::round(t.h / 10) * 10);
  // The rafter's underside in the frame at the face.
  Vec3 ry = raf.frame.y;
  if (ry.dot(up) < 0) ry = ry * -1.0;
  ry = unit(ry - along * ry.dot(along), up);
  const double half = t.h / 2;
  const Vec3 cut = f.point + n * tp;
  const Vec3 under0 = cut - ry * half;                              // rafter soffit at the end plate
  const Vec3 under1 = under0 + along * (length / std::max(along.dot(n), 0.3));
  auto onPlate = [&](const Vec3& p) { return p + along * ((cut - p).dot(n) / along.dot(n)); };
  const Vec3 start = onPlate(under0), deep = onPlate(under0 - ry * depth);
  const Vec3 tip = under1;
  const Vec3 nz = unit(raf.frame.z);
  Entity web = plateFrom({start, tip, deep}, nz, c.num("tw", stockPlate(t.tw)), c.text("material", raf.part.material), "HAUNCH_WEB");
  const ObjectId webId = out.add("haunch.web", web);
  const Vec3 down = unit(tip - deep);
  const double flen = (tip - deep).length();
  const double ft = c.num("tf", stockPlate(t.tf));
  Vec3 fn = unit(nz.cross(down));
  if (fn.dot(ry) > 0) fn = fn * -1.0;  // below the haunch web
  Entity flange = plate((deep + tip) * 0.5 + fn * (ft / 2), down, nz, fn, flen, t.b, ft, c.text("material", raf.part.material), "HAUNCH_FLANGE");
  const ObjectId flangeId = out.add("haunch.flange", flange);
  // The end plate over rafter and haunch.
  Defaults d = defaultsFor(t.h);
  d.bolt = c.num("d", std::max(d.bolt, 20.0));
  d.pitch = c.num("pitch", 3.5 * d.bolt);
  d.edge = c.num("edge", std::ceil(2 * d.bolt / 5) * 5);
  const double topAbove = half + c.num("topProjection", 10);
  const double belowSoffit = (under0 - deep).dot(ry);
  const double bottomBelow = half + belowSoffit + 10;
  const double height = topAbove + bottomBelow;
  const Vec3 centre = f.point + n * (tp / 2) + up * ((topAbove - bottomBelow) / 2 / std::max(up.dot(ry), 0.3));
  const double gauge = c.num("gauge", t.b >= 200 ? 100.0 : t.b >= 140 ? 90.0 : 60.0);
  const double width = c.num("b", std::min(std::max(t.b + 10, gauge + 2 * d.edge), f.width > 0 ? f.width : 1e9));
  const ObjectId plateId = out.add("plate", plate(centre, up, f.across, n, height, width, tp, c.text("material", raf.part.material), "END_PLATE"));
  out.cuts.push_back({raf.id, fitting(raf, e, cut, n * -1.0, "fit")});
  // Bolt rows: near the top, under the rafter's top flange, and above the haunch flange.
  const double firstRow = half - t.tf - d.edge - 5;
  const double lastRow = -(half + belowSoffit) + d.edge + 15;
  const int rows = std::max(2, int(std::floor((firstRow - lastRow) / d.pitch)) + 1);
  const double rowPitch = rows > 1 ? std::floor((firstRow - lastRow) / (rows - 1)) : 0;
  const double scale = 1 / std::max(up.dot(ry), 0.3);
  const BoltData bolts = boltsOf(c, d.bolt, plateId, {col.id}, f.point + up * (firstRow * scale), up * -1.0, n, rows, rowPitch * scale, 2,
                                 gauge, 2 * (std::max(tp, f.thickness) + 8));
  out.add("bolts", boltEntity(bolts));
  const double weld = c.num("weld", filletFor(t.tw, tp));
  out.add("weld.plate", weldEntity(raf.id, {plateId}, weld, {{cut + ry * half - nz * (t.b / 2), cut + ry * half + nz * (t.b / 2)},
                                                            {cut - ry * half, cut + ry * half}}));
  out.add("weld.web", weldEntity(raf.id, {webId}, filletFor(t.tw, t.tw), {{start, tip}}));
  out.add("weld.flange", weldEntity(raf.id, {flangeId, webId}, filletFor(t.tw, ft), {{deep, tip}, {start, deep}}));
  // Column stiffeners level with the rafter's top flange and the haunch flange.
  if (c.on("stiffeners", true) && col.section.shape == parts::Shape::I && !f.web) {
    const parts::Section& m = col.section;
    const double tk = stockPlate(std::max(t.tf, 10.0));
    int i = 0;
    for (const Vec3& level : {f.point + up * ((half - t.tf / 2) * scale), deep - n * tp}) {
      const double along2 = projectOn(col, level);
      for (int side : {1, -1}) {
        const double w = (m.b - m.tw) / 2 - 5, dp = m.h - 2 * m.tf;
        const Vec3 sc = centreAt(col, along2) + col.frame.z * (side * (m.tw / 2 + w / 2));
        Entity st = plate(sc, col.frame.y, col.frame.z * double(side), col.frame.x, dp, w, tk, c.text("material", col.part.material), "STIFFENER");
        const double ch = std::max(m.r1 + 5, 15.0);
        st.as<PartData>()->chamfers = {ch, 0, 0, ch};
        const std::string key = std::string("stiffener.") + (i == 0 ? "top" : "bottom") + (side > 0 ? ".right" : ".left");
        const ObjectId id = out.add(key, st);
        out.add(key + ".weld", weldEntity(col.id, {id}, filletFor(tk, m.tw),
                                          {{sc + col.frame.y * (dp / 2) - col.frame.z * (side * w / 2), sc + col.frame.y * (dp / 2) + col.frame.z * (side * w / 2)},
                                           {sc - col.frame.y * (dp / 2) - col.frame.z * (side * w / 2), sc - col.frame.y * (dp / 2) + col.frame.z * (side * w / 2)}}));
      }
      ++i;
    }
  }
}
}  // namespace

void addColumnComponents(std::vector<ComponentDef>& all) {
  all.push_back({1004, "Base plate", "Column base", "the column, then its foot", 0, 0, true,
                 {{"tp", "Plate thickness", "Plates", "by column depth"},
                  {"overhang", "Overhang", "Plates", "100"},
                  {"l", "Plate length", "Plates", "section + overhang"},
                  {"b", "Plate width", "Plates", "section + overhang"},
                  {"anchors", "Anchors", "Bolts", "4", {"2", "4", "6", "8"}},
                  {"d", "Anchor size", "Bolts", "24"},
                  {"edge", "Anchor edge distance", "Bolts", "40"},
                  {"tolerance", "Hole clearance", "Bolts", "6"},
                  {"chamfer", "Corner chamfer", "Plates", "0"},
                  {"weld", "Weld size", "Welds", "by thickness"},
                  {"material", "Material", "Plates", "as the column"}},
                 &solve1004});
  all.push_back({1002, "Cap plate", "Details", "the part, then the end", 0, 0, true,
                 {{"tp", "Plate thickness", "Plates", "by flange"},
                  {"overhang", "Overhang", "Plates", "0"},
                  {"chamfer", "Corner chamfer", "Plates", "0"},
                  {"weld", "Weld size", "Welds", "by thickness"},
                  {"material", "Material", "Plates", "as the part"}},
                 &solve1002});
  all.push_back({1003, "Stiffeners", "Details", "the part, then the place", 0, 0, true,
                 {{"tp", "Plate thickness", "Plates", "by flange"},
                  {"side", "Sides", "Plates", "both", {"both", "right", "left"}},
                  {"count", "Number", "Plates", "1"},
                  {"spacing", "Spacing", "Plates", "100"},
                  {"chamfer", "Corner chamfer", "Plates", "20"},
                  {"weld", "Weld size", "Welds", "by thickness"},
                  {"material", "Material", "Plates", "as the part"}},
                 &solve1003});
  all.push_back({40, "Haunch", "Moment", "the column, then the rafter", 1, 1, false,
                 {{"tp", "End plate thickness", "Plates", "by flange"},
                  {"length", "Haunch length", "Haunch", "1.5 x depth"},
                  {"depth", "Haunch depth", "Haunch", "rafter depth"},
                  {"tw", "Haunch web thickness", "Haunch", "rafter web"},
                  {"tf", "Haunch flange thickness", "Haunch", "rafter flange"},
                  {"d", "Bolt size", "Bolts", "20"},
                  {"pitch", "Row pitch", "Bolts", "3.5 d"},
                  {"edge", "Edge distance", "Bolts", "2 d"},
                  {"gauge", "Bolt gauge", "Bolts", "by width"},
                  {"stiffeners", "Column stiffeners", "Plates", "yes", {"yes", "no"}},
                  {"standard", "Bolt standard", "Bolts", "IS1364-8.8"},
                  {"material", "Material", "Plates", "as the rafter"}},
                 &solve40});
}

}  // namespace ak::steel::joint
