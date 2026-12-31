// End plates (144, 142), shear plates (146) and clip angles (141, 143).
#include "joint_helpers.hpp"
#include "registry.hpp"

#include <algorithm>
#include <cmath>

namespace ak::steel::joint {

namespace {
struct Common {
  Defaults d;
  double gauge = 0;
};

double defaultGauge(const parts::Section& s, double bolt) {
  double g = s.b >= 200 ? 100 : s.b >= 140 ? 80 : 60;
  return std::max(g, s.tw + 2 * (6 + boltSize(bolt).flats / 2 + 5));
}

void endPlateOne(JointContext& c, JointOutput& out, const InputPart& main, const InputPart& s, const std::string& pre,
                 ObjectId& plateId, std::size_t& boltsAt, Face& faceOut) {
  const End e = endNear(s, main);
  const Face f = faceTowards(main, s, e, out);
  faceOut = f;
  if (out.state == JointData::Failed) return;
  const parts::Section& t = s.section;
  Defaults d = defaultsFor(t.h);
  d.bolt = c.num("d", d.bolt);
  d.rows = int(c.num("rows", d.rows));
  d.pitch = c.num("pitch", d.pitch);
  d.edge = c.num("edge", d.edge);
  d.endT = c.num("tp", d.endT);
  const std::string kind = c.text("type", "partial");
  const bool extended = kind == "extended", flush = kind == "flush";
  if (c.text("rows", "").empty()) fitRows(d, clearWeb(t), out);
  else if (!extended) checkRows(d, clearWeb(t), out);
  double gauge = c.num("gauge", defaultGauge(t, d.bolt));
  double width = c.num("b", std::max(t.b, gauge + 2 * d.edge));
  if (!f.web && f.width > 0) width = std::min(width, f.width);
  if (width - gauge < 2 * 1.5 * (d.bolt + 2) - 1e-6) gauge = std::max(t.tw + boltSize(d.bolt).flats + 16, width - 2 * d.edge);

  const Vec3 n = f.normal, up = f.up;
  // The section's top and bottom seen on the plate.
  const double sHalf = t.h / 2 * std::fabs(s.frame.y.dot(up)) + t.b / 2 * std::fabs(s.frame.z.dot(up));
  const double rowsSpan = (d.rows - 1) * d.pitch;
  double top, bottom;  // of the plate, from the secondary's centre
  double firstRow;     // height of the top row
  if (extended) {
    firstRow = sHalf + d.edge;
    top = firstRow + d.edge, bottom = -sHalf - 10;
  } else if (flush) {
    top = sHalf + 10, bottom = -sHalf - 10;
    firstRow = rowsSpan / 2;
  } else {
    firstRow = rowsSpan / 2;
    top = firstRow + d.edge, bottom = -firstRow - d.edge;
  }
  top = c.num("top", top);
  const double height = c.num("h", top - bottom);
  bottom = top - height;

  const Vec3 onFace = f.point;
  const Vec3 centre = onFace + n * (d.endT / 2) + up * ((top + bottom) / 2);
  Entity pl = plate(centre, up, f.across, n, height, width, d.endT, c.text("material", s.part.material), "END_PLATE",
                    c.num("chamfer", 0));
  plateId = out.add(pre + "plate", pl);
  out.cuts.push_back({s.id, fitting(s, e, onFace + n * d.endT, n * -1.0, pre + "fit")});

  // Bolts through the plate and the main part.
  const double cut = 2 * (std::max(d.endT, f.thickness) + 8);
  if (extended) {
    const BoltData top1 = boltsOf(c, d.bolt, plateId, {main.id}, onFace + up * firstRow, up * -1.0, n, 1, 0, 2, gauge, cut);
    out.add(pre + "bolts.top", boltEntity(top1));
  }
  const double innerTop = extended ? std::min(sHalf - t.tf - std::max(t.r1, 5.0) - d.edge * 0.75, rowsSpan / 2) : firstRow;
  // An extended plate's inner rows hang from under the top flange: the lowest must still be on the web.
  if (extended && innerTop - rowsSpan < -clearWeb(t) / 2 - 1) out.problem("The bolt rows do not fit the depth of the section.");
  const BoltData bolts = boltsOf(c, d.bolt, plateId, {main.id}, onFace + up * innerTop, up * -1.0, n, d.rows, d.pitch, 2, gauge, cut);
  boltsAt = out.made.size();
  out.add(pre + "bolts", boltEntity(bolts));
  checkBoltRules(d.bolt, (width - gauge) / 2, d.rows > 1 ? d.pitch : 0, "End plate", out);

  // Plate welded to the secondary in the shop.
  const double weld = c.num("weld", filletFor(t.tw, d.endT));
  const Vec3 base = onFace + n * d.endT;
  const Vec3 sy = s.frame.y.dot(up) >= 0 ? s.frame.y : s.frame.y * -1.0;
  const double webHalf = std::min(clearWeb(t) / 2, t.h / 2 - t.tf);
  std::vector<std::pair<Vec3, Vec3>> path{{base + s.frame.z * (t.tw / 2) - sy * webHalf, base + s.frame.z * (t.tw / 2) + sy * webHalf},
                                          {base - s.frame.z * (t.tw / 2) - sy * webHalf, base - s.frame.z * (t.tw / 2) + sy * webHalf}};
  for (double level : {t.h / 2, -t.h / 2 + t.tf, t.h / 2 - t.tf, -t.h / 2})
    path.push_back({base + sy * level - s.frame.z * (t.b / 2), base + sy * level + s.frame.z * (t.b / 2)});
  out.add(pre + "weld", weldEntity(s.id, {plateId}, weld, path));

  notchClear(c, main, s, e, f, d.endT, out, pre);
}

// Stiffeners in a column behind the secondary's flanges.
void columnStiffeners(JointContext& c, JointOutput& out, const InputPart& main, const InputPart& s, const Face& f, const std::string& pre) {
  if (f.web || main.section.shape != parts::Shape::I) return;
  const std::string how = c.text("stiffeners", "auto");
  if (how == "none" || (how == "auto" && c.text("type", "partial") != "extended")) return;
  const parts::Section& m = main.section;
  const parts::Section& t = s.section;
  const double tk = c.num("ts", stockPlate(std::max(t.tf, 8.0)));
  const Vec3 ax = main.frame.x;
  const double mid = (f.point - main.frame.origin).dot(ax);
  int i = 0;
  for (double level : {mid + t.h / 2 - t.tf / 2, mid - t.h / 2 + t.tf / 2}) {
    if (level < 0 || level > main.length) continue;
    for (int side : {1, -1}) {
      const double w = (m.b - m.tw) / 2 - 5, deep = m.h - 2 * m.tf;
      const Vec3 centre = centreAt(main, level) + main.frame.z * (side * (m.tw / 2 + w / 2));
      Entity st = plate(centre, main.frame.y, main.frame.z * double(side), ax, deep, w, tk, c.text("material", main.part.material),
                        "STIFFENER");
      st.as<PartData>()->chamfers = {std::max(m.r1 + 5, 15.0), 0, 0, std::max(m.r1 + 5, 15.0)};
      const std::string key = pre + "stiffener." + (i == 0 ? "a." : "b.") + (side > 0 ? "right" : "left");
      const ObjectId id = out.add(key, st);
      out.add(key + ".weld", weldEntity(main.id, {id}, filletFor(tk, m.tw),
                                        {{centre + main.frame.y * (deep / 2) - main.frame.z * (side * w / 2),
                                          centre + main.frame.y * (deep / 2) + main.frame.z * (side * w / 2)},
                                         {centre - main.frame.y * (deep / 2) - main.frame.z * (side * w / 2),
                                          centre - main.frame.y * (deep / 2) + main.frame.z * (side * w / 2)}}));
    }
    ++i;
  }
}

void solve144(JointContext& c, JointOutput& out) {
  ObjectId plate = kNoObject;
  std::size_t bolts = 0;
  Face f;
  endPlateOne(c, out, c.in[0], c.in[1], "", plate, bolts, f);
  if (out.state != JointData::Failed) columnStiffeners(c, out, c.in[0], c.in[1], f, "");
}

void solve142(JointContext& c, JointOutput& out) {
  ObjectId p1 = kNoObject, p2 = kNoObject;
  std::size_t b1 = 0, b2 = 0;
  Face f1, f2;
  endPlateOne(c, out, c.in[0], c.in[1], "1.", p1, b1, f1);
  if (out.state == JointData::Failed) return;
  if (c.in.size() < 3) return out.fail("Pick a second secondary part on the other side.");
  endPlateOne(c, out, c.in[0], c.in[2], "2.", p2, b2, f2);
  if (out.state == JointData::Failed) return;
  // Where the bolts line up through the main web, one bolt serves both plates.
  BoltData* a = out.made[b1].entity.as<BoltData>();
  BoltData* b = out.made[b2].entity.as<BoltData>();
  const bool opposite = a->normal.dot(b->normal) < -0.99;
  const Vec3 off = b->origin - a->origin;
  const bool aligned = opposite && (off - a->normal * off.dot(a->normal)).length() < 1 && a->dx == b->dx && a->dy == b->dy;
  if (aligned) {
    a->others.push_back(p2);
    a->cutLength = a->cutLength + 2 * std::fabs(off.dot(a->normal)) + 20;
    const std::string key = out.made[b2].key;
    out.made.erase(out.made.begin() + long(b2));
    // Placeholders after the removed one move down.
    for (auto& m : out.made) {
      auto fix = [&](ObjectId& id) {
        if (id >= kMade && id - kMade > b2) --id;
      };
      if (BoltData* x = m.entity.as<BoltData>()) {
        fix(x->boltTo);
        for (auto& o : x->others) fix(o);
      }
      if (WeldData* w = m.entity.as<WeldData>()) {
        fix(w->main);
        for (auto& o : w->others) fix(o);
      }
    }
  } else if (opposite) {
    out.problem("The two end plates' bolts do not line up through the main part.");
  }
}

// ---- 146 shear plate --------------------------------------------------------------------------
void solve146(JointContext& c, JointOutput& out) {
  const InputPart &main = c.in[0], &s = c.in[1];
  const End e = endNear(s, main);
  const Face f = faceTowards(main, s, e, out);
  if (out.state == JointData::Failed) return;
  const parts::Section& t = s.section;
  Defaults d = defaultsFor(t.h);
  d.bolt = c.num("d", d.bolt);
  d.rows = int(c.num("rows", d.rows));
  d.pitch = c.num("pitch", d.pitch);
  d.edge = c.num("edge", d.edge);
  d.finT = c.num("tp", d.finT);
  if (c.text("rows", "").empty()) fitRows(d, clearWeb(t), out);
  else checkRows(d, clearWeb(t), out);
  const int cols = std::max(1, int(c.num("cols", 1)));
  const double px = c.num("pitchx", 60), gap = c.num("gap", 10);
  const double endX = c.num("endDistance", d.edge);  // bolt to the secondary's end
  const Vec3 n = f.normal, up = f.up;
  const double side = c.text("side", "right") == "left" ? -1 : 1;
  Vec3 sz = s.frame.z - n * s.frame.z.dot(n);
  sz = unit(sz - up * sz.dot(up), f.across) * side;
  if (std::fabs(e.toMain.dot(n)) < 0.99) {
    const double angle = std::acos(std::min(1.0, std::fabs(e.toMain.dot(n)))) * 180 / 3.14159265358979323846;
    if (angle > 45) out.problem("The secondary meets the face at more than 45 degrees: check the plate and the welds.");
  }
  // Along the secondary, from the face: its own direction keeps the plate flat on the web at a skew.
  const Vec3 along = unit(e.toMain * -1.0, n);
  const double webZ = t.shape == parts::Shape::Channel ? -t.b / 2 + t.tw / 2 : 0;
  const Vec3 webCentre = f.point + s.frame.z * webZ;
  const double first = gap + endX;                        // face to the first column, along the member
  const double length = first + (cols - 1) * px + d.edge;  // face to the plate's far edge
  const double height = c.num("h", (d.rows - 1) * d.pitch + 2 * d.edge);
  const Vec3 normalPlate = unit(along.cross(up), sz);
  const Vec3 zOff = (normalPlate.dot(sz) >= 0 ? normalPlate : normalPlate * -1.0);
  const Vec3 offset = zOff * (t.tw / 2 + d.finT / 2);
  // The inner edge sits on the face, cut to its slope when the member comes in at an angle.
  auto faceAt = [&](double v) {
    const Vec3 start = webCentre + up * v + offset;
    const double k = along.dot(n);
    return start + along * (std::fabs(k) > 0.2 ? (f.point - start).dot(n) / k : 0);
  };
  const Vec3 a0 = faceAt(-height / 2), a1 = faceAt(height / 2);
  const Vec3 b1 = webCentre + up * (height / 2) + offset + along * length, b0 = webCentre - up * (height / 2) + offset + along * length;
  Entity pl = plateFrom({a0, b0, b1, a1}, zOff, d.finT, c.text("material", s.part.material), "SHEAR_PLATE");
  const ObjectId plateId = out.add("plate", pl);
  out.cuts.push_back({s.id, fitting(s, e, f.point + along * gap, along * -1.0, "fit")});

  const Vec3 origin = webCentre + zOff * (t.tw / 2) + along * (first + (cols - 1) * px / 2) + up * ((d.rows - 1) * d.pitch / 2);
  const BoltData bolts = boltsOf(c, d.bolt, s.id, {plateId}, origin, up * -1.0, zOff, d.rows, d.pitch, cols, px,
                                 2 * (std::max(t.tw, d.finT) + 6));
  out.add("bolts", boltEntity(bolts));
  checkBoltRules(d.bolt, d.edge, d.rows > 1 ? d.pitch : 0, "Shear plate", out);
  if (endX < 1.5 * (d.bolt + 2)) checkBoltRules(d.bolt, endX, 0, "the secondary's end", out);

  const double weld = c.num("weld", filletFor(d.finT, f.thickness));
  out.add("weld", weldEntity(main.id, {plateId}, weld,
                             {{faceAt(-height / 2) + zOff * (d.finT / 2), faceAt(height / 2) + zOff * (d.finT / 2)},
                              {faceAt(-height / 2) - zOff * (d.finT / 2), faceAt(height / 2) - zOff * (d.finT / 2)}}));
  notchClear(c, main, s, e, f, gap, out, "");
}

// ---- 141 / 143 clip angles --------------------------------------------------------------------
struct ClipMade {
  std::vector<std::size_t> mainBolts;
  std::vector<ObjectId> angles;
};
ClipMade clipOne(JointContext& c, JointOutput& out, const InputPart& main, const InputPart& s, const std::string& pre) {
  ClipMade made;
  const End e = endNear(s, main);
  const Face f = faceTowards(main, s, e, out);
  if (out.state == JointData::Failed) return made;
  const parts::Section& t = s.section;
  Defaults d = defaultsFor(t.h);
  d.bolt = c.num("d", d.bolt);
  d.rows = int(c.num("rows", d.rows));
  d.pitch = c.num("pitch", d.pitch);
  d.edge = c.num("edge", std::min(d.edge, 35.0));
  if (c.text("rows", "").empty()) fitRows(d, clearWeb(t), out);
  else checkRows(d, clearWeb(t), out);
  const std::string profile = c.text("profile", t.h <= 225 ? "ISA65X65X6" : t.h <= 450 ? "ISA75X75X8" : "ISA90X90X10");
  const auto angle = sectionFor(profile);
  if (!angle || angle->shape != parts::Shape::Angle) {
    out.fail("'" + profile + "' is not an angle profile.");
    return made;
  }
  const Vec3 n = f.normal, up = f.up;
  if (std::fabs(e.toMain.dot(n)) < 0.999) out.problem("Clip angles need the secondary square to the face: use a shear plate or a bent plate.");
  const double gap = c.num("gap", 10);
  const double height = (d.rows - 1) * d.pitch + 2 * d.edge;
  const Vec3 sz = unit(s.frame.z - n * s.frame.z.dot(n), f.across);
  // The bolt line from the heel: as far out as the leg's edge distance allows.
  const double edgeMin = 1.5 * (d.bolt + 2);
  const double gaugeS = c.num("gaugeWeb", std::floor((angle->h - edgeMin) / 5) * 5);
  const double gaugeM = c.num("gaugeMain", std::floor((angle->b - edgeMin) / 5) * 5);
  const bool channel = t.shape == parts::Shape::Channel;
  const double webZ = channel ? -t.b / 2 + t.tw / 2 : 0;
  std::vector<ObjectId> sides;
  const std::string which = c.text("sides", "both");
  for (int side : {1, -1}) {
    if ((which == "right" && side < 0) || (which == "left" && side > 0)) continue;
    const Vec3 Z = sz * double(side);
    const Vec3 corner = f.point + s.frame.z * webZ + Z * (t.tw / 2);
    const Vec3 centre = corner + n * (angle->h / 2) + Z * (angle->b / 2);
    const Vec3 along = unit(n.cross(Z), up);
    Entity a = member(centre - along * (height / 2), centre + along * (height / 2), n, profile, c.text("material", s.part.material),
                      "CLIP_ANGLE");
    const ObjectId id = out.add(pre + (side > 0 ? "angle.right" : "angle.left"), a);
    sides.push_back(id);
  }
  out.cuts.push_back({s.id, fitting(s, e, f.point + n * gap, n * -1.0, pre + "fit")});
  const double top = (d.rows - 1) * d.pitch / 2;
  const BoltData web = boltsOf(c, d.bolt, s.id, sides, f.point + s.frame.z * webZ + n * gaugeS + up * top, up * -1.0, sz, d.rows,
                               d.pitch, 1, 0, t.tw + 2 * angle->tw + 10);
  out.add(pre + "bolts.web", boltEntity(web));
  int i = 0;
  for (int side : {1, -1}) {
    if ((which == "right" && side < 0) || (which == "left" && side > 0)) continue;
    const Vec3 Z = sz * double(side);
    BoltData mb = boltsOf(c, d.bolt, sides[std::size_t(i)], {main.id}, f.point + s.frame.z * webZ + Z * (t.tw / 2 + gaugeM) + up * top,
                          up * -1.0, n, d.rows, d.pitch, 1, 0, 2 * (std::max(angle->tw, f.thickness) + 8));
    made.mainBolts.push_back(out.made.size());
    out.add(pre + (side > 0 ? "bolts.main.right" : "bolts.main.left"), boltEntity(mb));
    ++i;
  }
  // The web leg bolts are shop bolts, so the angles belong to the secondary's assembly.
  for (auto& m : out.made)
    if (m.key == pre + "bolts.web") m.entity.as<BoltData>()->site = c.text("webBolts", "workshop") == "site";
  checkBoltRules(d.bolt, d.edge, d.rows > 1 ? d.pitch : 0, "Clip angle", out);
  checkBoltRules(d.bolt, angle->h - gaugeS, 0, "the clip angle leg", out);
  made.angles = sides;
  notchClear(c, main, s, e, f, gap, out, pre);
  return made;
}

void solve141(JointContext& c, JointOutput& out) { clipOne(c, out, c.in[0], c.in[1], ""); }
void solve143(JointContext& c, JointOutput& out) {
  clipOne(c, out, c.in[0], c.in[1], "1.");
  if (out.state == JointData::Failed) return;
  if (c.in.size() < 3) return out.fail("Pick a second secondary part on the other side.");
  clipOne(c, out, c.in[0], c.in[2], "2.");
  if (out.state == JointData::Failed || !c.in[0].section.tw) return;
  // Bolts that line up through the main web serve both sides.
  for (std::size_t i = 0; i < out.made.size(); ++i) {
    BoltData* a = out.made[i].entity.as<BoltData>();
    if (!a || out.made[i].key.rfind("1.bolts.main", 0) != 0) continue;
    for (std::size_t j = 0; j < out.made.size(); ++j) {
      BoltData* b = out.made[j].entity.as<BoltData>();
      if (!b || out.made[j].key.rfind("2.bolts.main", 0) != 0) continue;
      const Vec3 off = b->origin - a->origin;
      if (a->normal.dot(b->normal) > -0.99 || (off - a->normal * off.dot(a->normal)).length() > 1 || a->dx != b->dx) continue;
      a->others.push_back(b->boltTo);
      a->cutLength += 2 * std::fabs(off.dot(a->normal)) + 20;
      b->count = 0;  // dropped below
      b->shape = BoltData::List;
      b->dx.clear(), b->dy.clear();
      break;
    }
  }
  // Remove the emptied groups, keeping the placeholders right.
  for (std::size_t j = out.made.size(); j-- > 0;) {
    const BoltData* b = out.made[j].entity.as<BoltData>();
    if (!b || !(b->shape == BoltData::List && b->dx.empty())) continue;
    out.made.erase(out.made.begin() + long(j));
    for (auto& m : out.made) {
      auto fix = [&](ObjectId& id) {
        if (id >= kMade && id - kMade > j) --id;
      };
      if (BoltData* x = m.entity.as<BoltData>()) {
        fix(x->boltTo);
        for (auto& o : x->others) fix(o);
      }
      if (WeldData* w = m.entity.as<WeldData>()) {
        fix(w->main);
        for (auto& o : w->others) fix(o);
      }
    }
  }
}

std::vector<Field> boltFields() {
  return {{"d", "Bolt size", "Bolts", "by beam depth"},   {"standard", "Bolt standard", "Bolts", "IS1364-8.8"},
          {"rows", "Bolt rows", "Bolts", "by beam depth"}, {"pitch", "Row pitch", "Bolts", "by size"},
          {"edge", "Edge distance", "Bolts", "by size"},   {"tolerance", "Hole tolerance", "Bolts", "2"},
          {"boltAt", "Bolts fitted", "Bolts", "site", {"site", "workshop"}}};
}
std::vector<Field> with(std::vector<Field> a, const std::vector<Field>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}
}  // namespace

void addPlateComponents(std::vector<ComponentDef>& all) {
  const std::vector<Field> endFields = with(
      {{"tp", "Plate thickness", "Plates", "by beam depth"},
       {"type", "Plate type", "Plates", "partial", {"partial", "flush", "extended"}},
       {"b", "Plate width", "Plates", "section width"},
       {"h", "Plate height", "Plates", "by bolt rows"},
       {"gauge", "Bolt gauge", "Bolts", "by width"},
       {"weld", "Weld size", "Welds", "by thickness"},
       {"stiffeners", "Column stiffeners", "Plates", "auto", {"auto", "none", "always"}},
       {"material", "Material", "Plates", "as the secondary"},
       {"notchClearance", "Notch clearance", "Notch", "10"}},
      boltFields());
  all.push_back({144, "End plate", "Beam to column and beam", "main part, then the secondary", 1, 1, false, endFields, &solve144});
  all.push_back({142, "Two sided end plate", "Beam to beam", "main part, then two secondaries", 2, 2, false, endFields, &solve142});
  all.push_back({146, "Shear plate simple", "Beam to beam", "main part, then the secondary", 1, 1, false,
                 with({{"tp", "Plate thickness", "Plates", "by beam depth"},
                       {"h", "Plate height", "Plates", "by bolt rows"},
                       {"cols", "Bolt columns", "Bolts", "1"},
                       {"pitchx", "Column pitch", "Bolts", "60"},
                       {"gap", "Gap to the main part", "Parts", "10"},
                       {"endDistance", "Bolt to beam end", "Bolts", "as edge"},
                       {"side", "Plate side", "Plates", "right", {"right", "left"}},
                       {"weld", "Weld size", "Welds", "by thickness"},
                       {"material", "Material", "Plates", "as the secondary"},
                       {"notchClearance", "Notch clearance", "Notch", "10"}},
                      boltFields()),
                 &solve146});
  const std::vector<Field> clip = with({{"profile", "Angle profile", "Parts", "by beam depth"},
                                        {"sides", "Angles", "Parts", "both", {"both", "right", "left"}},
                                        {"gap", "Gap to the main part", "Parts", "10"},
                                        {"gaugeWeb", "Gauge on the beam", "Bolts", "by leg"},
                                        {"gaugeMain", "Gauge on the main part", "Bolts", "by leg"},
                                        {"webBolts", "Beam leg bolts", "Bolts", "workshop", {"workshop", "site"}},
                                        {"material", "Material", "Parts", "as the secondary"},
                                        {"notchClearance", "Notch clearance", "Notch", "10"}},
                                       boltFields());
  all.push_back({141, "Clip angle", "Beam to beam", "main part, then the secondary", 1, 1, false, clip, &solve141});
  all.push_back({143, "Two sided clip angle", "Beam to beam", "main part, then two secondaries", 2, 2, false, clip, &solve143});
}

}  // namespace ak::steel::joint
