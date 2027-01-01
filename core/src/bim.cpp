// Akriti core: levels and IFC4 export (written directly as STEP physical file text).
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/steel.hpp>
#include <TopExp_Explorer.hxx>
#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/units.hpp>
#include <akriti/geometry.hpp>
#include <akriti/tessellate.hpp>
#include <TopLoc_Location.hxx>
#include <gp_XYZ.hxx>
#include <gp_Trsf.hxx>
#include <gp_Mat.hxx>
#include <akriti/work.hpp>
#include <akriti/version.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::bim {

using json = nlohmann::json;

namespace {
constexpr const char* kLevels = "akriti.levels";
constexpr const char* kCurrent = "akriti.currentLevel";
constexpr const char* kDefaultLevel = "Ground floor";

std::map<std::string, double> levelMap(const Document& doc) {
  std::map<std::string, double> m;
  auto& n = doc.state().notes;
  if (auto it = n.find(kLevels); it != n.end()) {
    json j = json::parse(it->second, nullptr, false);
    if (j.is_object())
      for (auto& [k, v] : j.items())
        if (v.is_number()) m[k] = v.get<double>();
  }
  return m;
}

void saveLevels(Document& doc, const std::map<std::string, double>& m) {
  json j = json::object();
  for (auto& [k, v] : m) j[k] = v;
  doc.setNote(kLevels, j.dump());
}
}  // namespace

std::vector<Level> levels(const Document& doc) {
  auto m = levelMap(doc);
  // Levels named on objects but not in the table sit at 0.
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && !o->bim->level.empty() && !m.count(o->bim->level)) m[o->bim->level] = 0;
  if (m.empty()) m[kDefaultLevel] = 0;
  std::vector<Level> out;
  for (auto& [k, v] : m) out.push_back({k, v});
  std::stable_sort(out.begin(), out.end(), [](const Level& a, const Level& b) { return a.elevation < b.elevation; });
  return out;
}

void setLevel(Document& doc, const std::string& name, double elevation) {
  if (name.empty()) throw std::runtime_error("a level needs a name");
  auto m = levelMap(doc);
  m[name] = elevation;
  saveLevels(doc, m);
}

bool removeLevel(Document& doc, const std::string& name) {
  auto m = levelMap(doc);
  if (!m.erase(name)) return false;
  saveLevels(doc, m);
  return true;
}

std::string currentLevel(const Document& doc) {
  auto& n = doc.state().notes;
  if (auto it = n.find(kCurrent); it != n.end() && !it->second.empty()) return it->second;
  return levels(doc).front().name;
}

void setCurrentLevel(Document& doc, const std::string& name) {
  auto m = levelMap(doc);
  if (!m.count(name)) m[name] = 0, saveLevels(doc, m);
  doc.setNote(kCurrent, name);
}

double elevationOf(const Document& doc, const std::string& level) {
  for (auto& l : levels(doc))
    if (l.name == level) return l.elevation;
  return 0;
}

std::vector<std::string> ifcClasses() {
  return {"IfcWall",    "IfcSlab",       "IfcColumn",     "IfcBeam",      "IfcDoor",   "IfcWindow",
          "IfcRoof",    "IfcStair",      "IfcRailing",    "IfcFurniture", "IfcPlate",  "IfcMember",
          "IfcCovering", "IfcPipeSegment", "IfcDuctSegment", "IfcBuildingElementProxy"};
}

std::string compressGuid(std::uint64_t hi, std::uint64_t lo) {
  static const char* A = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$";
  // 128 bits -> 2 bits + 21 x 6 bits, most significant first.
  std::string s(22, '0');
  s[0] = A[(hi >> 62) & 0x3];
  for (int i = 1; i < 22; ++i) {
    int bit = 126 - 6 * i;  // lowest bit index of this group
    unsigned v;
    if (bit >= 64) v = unsigned((hi >> (bit - 64)) & 0x3F);
    else if (bit + 6 <= 64) v = unsigned((lo >> bit) & 0x3F);
    else v = unsigned(((hi << (64 - bit)) | (lo >> bit)) & 0x3F);
    s[i] = A[v];
  }
  return s;
}

namespace {

std::uint64_t mix(std::uint64_t x) {
  x += 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

// IFC string: quotes doubled, anything outside printable ASCII as \X2\hhhh\X0\.
std::string ifcStr(const std::string& utf8) {
  std::string out = "'";
  for (std::size_t i = 0; i < utf8.size();) {
    unsigned char c = utf8[i];
    unsigned cp;
    int n;
    if (c < 0x80) cp = c, n = 1;
    else if ((c >> 5) == 6) cp = c & 0x1F, n = 2;
    else if ((c >> 4) == 14) cp = c & 0x0F, n = 3;
    else cp = c & 0x07, n = 4;
    for (int k = 1; k < n && i + k < utf8.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3F);
    i += n;
    if (cp == '\'') out += "''";
    else if (cp == '\\') out += "\\\\";
    else if (cp >= 32 && cp < 127) out += char(cp);
    else if (cp <= 0xFFFF) {
      char b[16];
      std::snprintf(b, sizeof b, "\\X2\\%04X\\X0\\", cp);
      out += b;
    }
  }
  return out + "'";
}

std::string real(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.10g", v);
  std::string s = b;
  if (s.find_first_of(".eE") == std::string::npos) s += ".";
  else if (s.find('.') == std::string::npos) {
    auto e = s.find_first_of("eE");
    s.insert(e, ".");
  }
  return s;
}

struct Writer {
  std::ostringstream data;
  int next = 1;
  int add(const std::string& entity) {
    int id = next++;
    data << '#' << id << '=' << entity << ";\n";
    return id;
  }
  static std::string ref(int id) { return "#" + std::to_string(id); }
  static std::string list(const std::vector<int>& ids) {
    std::string s = "(";
    for (std::size_t i = 0; i < ids.size(); ++i) s += (i ? "," : "") + ref(ids[i]);
    return s + ")";
  }
};

bool exportable(const Object& o) {
  auto k = o.kind();
  return !o.annotation && (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh || (k == GeomKind::Block && TopExp_Explorer(o.shape, TopAbs_FACE).More()));
}

int attributeCount(const std::string& cls) {
  if (cls == "IfcDoor" || cls == "IfcWindow") return 13;
  return 9;
}

}  // namespace

IfcReport exportIfc(const Document& doc, const std::string& path, const std::vector<ObjectId>& ids) {
  if (doc.state().units != LengthUnit::Millimetre) {  // the file is written in mm
    Document mm;
    units::copyInMm(doc, mm);
    return exportIfc(mm, path, ids);
  }
  std::vector<ObjectPtr> objs;
  if (ids.empty()) {
    for (auto& [id, o] : doc.state().objects)
      if (doc.isVisible(*o, {}) && exportable(*o) && !o->userText.count(kViewKey)) objs.push_back(o);
  } else {
    for (auto id : ids)
      if (auto o = doc.get(id); o && exportable(*o) && !o->userText.count(kViewKey)) objs.push_back(o);
  }
  // Of the steel, only what is built: members, plates and bolts (not joint marks, grids or lines).
  std::erase_if(objs, [](const ObjectPtr& o) {
    return o->steel && !o->steel->as<steel::PartData>() && !o->steel->as<steel::BoltData>();
  });
  if (objs.empty()) throw std::runtime_error("nothing to export: IFC takes solids, surfaces and meshes");
  std::map<ObjectId, steel::Marks> steelMarks;
  if (std::any_of(objs.begin(), objs.end(), [](const ObjectPtr& o) { return o->steel != nullptr; })) steelMarks = steel::marks(doc);
  std::map<ObjectId, int> elementOf;                   // steel object -> its element
  std::map<ObjectId, std::string> storeyOfElement;

  // Stable GlobalIds: from the stored one, or derived from the document seed and object id.
  std::uint64_t seed = 0;
  if (auto it = doc.state().notes.find("akriti.docid"); it != doc.state().notes.end())
    for (char ch : it->second) seed = mix(seed ^ static_cast<unsigned char>(ch));
  std::uint64_t counter = 0;
  auto newGuid = [&](std::uint64_t key) { return compressGuid(mix(seed ^ key), mix(key * 31 + seed + 7)); };
  auto relGuid = [&]() { return ifcStr(newGuid(0xABCDEF0000000000ull + ++counter)); };

  Writer w;
  std::string projectName = doc.state().notes.count("akriti.title.Project") ? doc.state().notes.at("akriti.title.Project") : "";
  if (projectName.empty()) projectName = AK_APP_NAME " project";

  int units[4];
  units[0] = w.add("IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)");
  units[1] = w.add("IFCSIUNIT(*,.AREAUNIT.,$,.SQUARE_METRE.)");
  units[2] = w.add("IFCSIUNIT(*,.VOLUMEUNIT.,$,.CUBIC_METRE.)");
  units[3] = w.add("IFCSIUNIT(*,.PLANEANGLEUNIT.,$,.RADIAN.)");
  int unitAssign = w.add("IFCUNITASSIGNMENT(" + Writer::list({units[0], units[1], units[2], units[3]}) + ")");
  int origin = w.add("IFCCARTESIANPOINT((0.,0.,0.))");
  int zDir = w.add("IFCDIRECTION((0.,0.,1.))");
  int xDir = w.add("IFCDIRECTION((1.,0.,0.))");
  int worldAx = w.add("IFCAXIS2PLACEMENT3D(" + Writer::ref(origin) + "," + Writer::ref(zDir) + "," + Writer::ref(xDir) + ")");
  int ctx = w.add("IFCGEOMETRICREPRESENTATIONCONTEXT($,'Model',3,1.E-05," + Writer::ref(worldAx) + ",$)");
  int body = w.add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT('Body','Model',*,*,*,*," + Writer::ref(ctx) + ",$,.MODEL_VIEW.,$)");
  int project = w.add("IFCPROJECT(" + ifcStr(newGuid(1)) + ",$," + ifcStr(projectName) + ",$,$,$,$,(" + Writer::ref(ctx) +
                      ")," + Writer::ref(unitAssign) + ")");
  auto placement = [&](int relTo, double z) {
    int p = z == 0 ? origin : w.add("IFCCARTESIANPOINT((0.,0.," + real(z) + "))");
    int ax = w.add("IFCAXIS2PLACEMENT3D(" + Writer::ref(p) + ",$,$)");
    return w.add("IFCLOCALPLACEMENT(" + (relTo ? Writer::ref(relTo) : std::string("$")) + "," + Writer::ref(ax) + ")");
  };
  int sitePl = placement(0, 0);
  int site = w.add("IFCSITE(" + ifcStr(newGuid(2)) + ",$,'Site',$,$," + Writer::ref(sitePl) + ",$,$,.ELEMENT.,$,$,$,$,$)");
  int bldPl = placement(sitePl, 0);
  int building = w.add("IFCBUILDING(" + ifcStr(newGuid(3)) + ",$,'Building',$,$," + Writer::ref(bldPl) + ",$,$,.ELEMENT.,$,$,$)");
  w.add("IFCRELAGGREGATES(" + relGuid() + ",$,$,$," + Writer::ref(project) + ",(" + Writer::ref(site) + "))");
  w.add("IFCRELAGGREGATES(" + relGuid() + ",$,$,$," + Writer::ref(site) + ",(" + Writer::ref(building) + "))");

  // Storeys: every level any exported object uses, plus the default one.
  std::map<std::string, int> storeyId, storeyPlacement;
  std::vector<int> storeys;
  for (auto& l : levels(doc)) {
    bool used = false;
    for (auto& o : objs) used |= (o->bim && o->bim->level == l.name) || ((!o->bim || o->bim->level.empty()) && l.name == levels(doc).front().name);
    if (!used) continue;
    int pl = placement(bldPl, l.elevation);
    std::uint64_t key = 100;  // by name, so that a level keeps its GlobalId when others are added
    for (char ch : l.name) key = mix(key ^ static_cast<unsigned char>(ch));
    int st = w.add("IFCBUILDINGSTOREY(" + ifcStr(newGuid(key)) + ",$," + ifcStr(l.name) + ",$,$," + Writer::ref(pl) +
                   ",$,$,.ELEMENT.," + real(l.elevation) + ")");
    storeyId[l.name] = st;
    storeyPlacement[l.name] = pl;
    storeys.push_back(st);
  }
  w.add("IFCRELAGGREGATES(" + relGuid() + ",$,$,$," + Writer::ref(building) + "," + Writer::list(storeys) + ")");

  std::map<std::string, std::vector<int>> byStorey, byMaterial;
  IfcReport rep;
  // Steel repeats itself: a shape that several elements stand on is written once, as a map, and each element
  // only says where it puts it.
  std::map<const void*, int> uses, mapOf;
  for (auto& o : objs)
    if (o->steel && !o->shape.IsNull()) ++uses[o->shape.TShape().get()];
  auto faceSet = [&](const DisplayMesh& m, double elev, bool closed) {
    std::ostringstream pts, idx;
    pts << "IFCCARTESIANPOINTLIST3D((";
    for (std::size_t i = 0; i < m.positions.size(); i += 3) {
      pts << (i ? "," : "") << '(' << real(m.origin.x + m.positions[i]) << ',' << real(m.origin.y + m.positions[i + 1])
          << ',' << real(m.origin.z + m.positions[i + 2] - elev) << ')';
    }
    pts << "))";
    int pl = w.add(pts.str());
    idx << "IFCTRIANGULATEDFACESET(" << Writer::ref(pl) << ",$," << (closed ? ".T." : ".F.") << ",(";
    for (std::size_t i = 0; i < m.indices.size(); i += 3)
      idx << (i ? "," : "") << '(' << m.indices[i] + 1 << ',' << m.indices[i + 1] + 1 << ',' << m.indices[i + 2] + 1 << ')';
    idx << "),$)";
    return w.add(idx.str());
  };
  std::map<std::string, int> directions;
  auto direction = [&](const gp_XYZ& d) {
    const std::string text = "IFCDIRECTION((" + real(d.X()) + "," + real(d.Y()) + "," + real(d.Z()) + "))";
    int& id = directions[text];
    if (!id) id = w.add(text);
    return id;
  };
  for (auto& o : objs) {
    work::check();
    std::string level = (o->bim && !o->bim->level.empty()) ? o->bim->level : levels(doc).front().name;
    if (!storeyId.count(level)) level = storeys.empty() ? "" : storeyId.begin()->first;
    double elev = elevationOf(doc, level);
    // Body: triangles in storey coordinates (model z minus the storey elevation).
    const bool closed = o->kind() == GeomKind::Solid;
    const gp_Trsf at = o->shape.Location().Transformation();
    const bool shared = o->steel && !o->shape.IsNull() && uses[o->shape.TShape().get()] > 1 && !at.IsNegative() &&
                        std::abs(at.ScaleFactor() - 1) < 1e-12;
    int sr = 0;
    if (shared) {
      int& map = mapOf[o->shape.TShape().get()];
      if (!map) {
        const DisplayMesh m = tessellate(o->shape.Located(TopLoc_Location()));
        if (m.indices.empty()) continue;
        const int fs = faceSet(m, 0, closed);
        const int own = w.add("IFCSHAPEREPRESENTATION(" + Writer::ref(body) + ",'Body','Tessellation',(" + Writer::ref(fs) + "))");
        map = w.add("IFCREPRESENTATIONMAP(" + Writer::ref(worldAx) + "," + Writer::ref(own) + ")");
      }
      const gp_Mat turn = at.VectorialPart();
      const gp_XYZ to = at.TranslationPart();
      const int where = w.add("IFCCARTESIANPOINT((" + real(to.X()) + "," + real(to.Y()) + "," + real(to.Z() - elev) + "))");
      const int x = direction(turn.Column(1)), y = direction(turn.Column(2)), z = direction(turn.Column(3));
      const int op = w.add("IFCCARTESIANTRANSFORMATIONOPERATOR3D(" + Writer::ref(x) + "," + Writer::ref(y) + "," + Writer::ref(where) +
                           ",1.," + Writer::ref(z) + ")");
      const int item = w.add("IFCMAPPEDITEM(" + Writer::ref(map) + "," + Writer::ref(op) + ")");
      sr = w.add("IFCSHAPEREPRESENTATION(" + Writer::ref(body) + ",'Body','MappedRepresentation',(" + Writer::ref(item) + "))");
    } else {
      const DisplayMesh m = tessellate(o->shape);
      if (m.indices.empty()) continue;
      const int fs = faceSet(m, elev, closed);
      sr = w.add("IFCSHAPEREPRESENTATION(" + Writer::ref(body) + ",'Body','Tessellation',(" + Writer::ref(fs) + "))");
    }
    int pds = w.add("IFCPRODUCTDEFINITIONSHAPE($,$,(" + Writer::ref(sr) + "))");
    int epl = placement(storeyPlacement.count(level) ? storeyPlacement[level] : bldPl, 0);

    std::string cls = o->bim ? o->bim->ifcClass : "IfcBuildingElementProxy";
    const steel::PartData* sp = o->steel ? o->steel->as<steel::PartData>() : nullptr;
    const steel::BoltData* sb = o->steel ? o->steel->as<steel::BoltData>() : nullptr;
    if (sp) cls = sp->form == steel::PartData::PlateForm ? "IfcPlate" : sp->type == "Column" ? "IfcColumn" : sp->type == "Beam" ? "IfcBeam" : "IfcMember";
    if (sb) cls = "IfcMechanicalFastener";
    auto known = ifcClasses();
    std::string objectType = "$";
    if (!sb && !(sp && (cls == "IfcPlate" || cls == "IfcMember")) && std::find(known.begin(), known.end(), cls) == known.end()) {
      objectType = ifcStr(cls);
      cls = "IfcBuildingElementProxy";
    }
    std::string upper = cls;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    std::string guid = (o->bim && o->bim->globalId.size() == 22) ? o->bim->globalId : newGuid(0x1000000ull + o->id);
    std::string name = o->name.empty() ? cls.substr(3) + " " + std::to_string(o->id) : o->name;
    if (o->steel) {
      std::uint64_t key = 14695981039346656037ull;
      for (char ch : o->steel->guid) key = (key ^ static_cast<unsigned char>(ch)) * 1099511628211ull;
      guid = compressGuid(mix(key), mix(key * 31 + 7));
    }
    if (sp) name = sp->name, objectType = ifcStr(sp->profile);
    if (sb) name = steel::boltName(*sb, o->steel->boltLength), objectType = ifcStr(sb->standard);
    std::string head = upper + "(" + ifcStr(guid) + ",$," + ifcStr(name) + ",$," + objectType + "," + Writer::ref(epl) + "," +
                       Writer::ref(pds) + "," + ifcStr("#" + std::to_string(o->id));
    std::string tail = attributeCount(cls) == 13 ? ",$,$,.NOTDEFINED.,.NOTDEFINED.,$)" : ",.NOTDEFINED.)";
    if (sb) tail = "," + real(sb->size) + "," + real(o->steel->boltLength) + ",.BOLT.)";
    int el = w.add(head + tail);
    byStorey[level].push_back(el);
    ++rep.elements;
    if (o->bim && !o->bim->material.empty()) byMaterial[o->bim->material].push_back(el);
    if (sp) byMaterial[sp->material].push_back(el);
    if (o->steel) elementOf[o->id] = el, storeyOfElement[o->id] = level;

    // Properties: BIM properties and user text, one set each.
    auto pset = [&](const std::string& setName, const std::map<std::string, std::string>& kv) {
      if (kv.empty()) return;
      std::vector<int> props;
      for (auto& [k, v] : kv)
        props.push_back(w.add("IFCPROPERTYSINGLEVALUE(" + ifcStr(k) + ",$,IFCLABEL(" + ifcStr(v) + "),$)"));
      int ps = w.add("IFCPROPERTYSET(" + relGuid() + ",$," + ifcStr(setName) + ",$," + Writer::list(props) + ")");
      w.add("IFCRELDEFINESBYPROPERTIES(" + relGuid() + ",$,$,$,(" + Writer::ref(el) + ")," + Writer::ref(ps) + ")");
    };
    if (o->bim) pset(AK_APP_NAME "_Properties", o->bim->properties);
    pset(AK_APP_NAME "_UserText", o->userText);
    if (sp) {
      std::map<std::string, std::string> kv{{"Profile", sp->profile}, {"Material", sp->material}, {"Class", std::to_string(sp->klass)},
                                            {"Phase", std::to_string(o->steel->phase)},
                                            {"Weight", real(std::round(steel::weightOf(*o->steel) * 100) / 100)},
                                            {"Length", real(std::round(steel::cutLength(*o->steel)))}};
      if (const auto m = steelMarks.find(o->id); m != steelMarks.end()) {
        if (!m->second.part.empty()) kv["PartMark"] = m->second.shownPart();
        if (!m->second.assembly.empty()) kv["AssemblyMark"] = m->second.shownAssembly();
      }
      pset(AK_APP_NAME "_Steel", kv);
    }
  }
  // Steel assemblies: the pieces hang under one element, which sits on the storey in their place.
  if (!steelMarks.empty())
    for (const steel::Assembly& a : steel::assemblies(doc)) {
      std::vector<int> held;
      std::vector<ObjectId> ids = a.parts;
      ids.insert(ids.end(), a.bolts.begin(), a.bolts.end());
      for (ObjectId id : ids)
        if (elementOf.count(id)) held.push_back(elementOf[id]);
      if (held.size() < 2 || !elementOf.count(a.main)) continue;
      const std::string level = storeyOfElement[a.main];
      for (ObjectId id : ids)
        if (elementOf.count(id)) std::erase(byStorey[storeyOfElement[id]], elementOf[id]);
      const auto m = steelMarks.find(a.main);
      const std::string mark = m == steelMarks.end() || m->second.assembly.empty() ? "Assembly" : m->second.shownAssembly();
      const int pl = placement(storeyPlacement.count(level) ? storeyPlacement[level] : bldPl, 0);
      const int whole = w.add("IFCELEMENTASSEMBLY(" + ifcStr(newGuid(0x2000000ull + a.main)) + ",$," + ifcStr(mark) + ",$,$," +
                              Writer::ref(pl) + ",$,$,.FACTORY.,.NOTDEFINED.)");
      byStorey[level].push_back(whole);
      w.add("IFCRELAGGREGATES(" + relGuid() + ",$,$,$," + Writer::ref(whole) + "," + Writer::list(held) + ")");
    }
  for (auto& [level, els] : byStorey)
    if (!els.empty()) w.add("IFCRELCONTAINEDINSPATIALSTRUCTURE(" + relGuid() + ",$,$,$," + Writer::list(els) + "," +
          Writer::ref(storeyId.count(level) ? storeyId[level] : building) + ")");
  for (auto& [mat, els] : byMaterial) {
    int mt = w.add("IFCMATERIAL(" + ifcStr(mat) + ",$,$)");
    w.add("IFCRELASSOCIATESMATERIAL(" + relGuid() + ",$,$,$," + Writer::list(els) + "," + Writer::ref(mt) + ")");
  }
  rep.storeys = int(storeys.size());

  std::time_t t = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
  std::string file = path.substr(path.find_last_of("/\\") == std::string::npos ? 0 : path.find_last_of("/\\") + 1);
  std::ostringstream out;
  out << "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('ViewDefinition [ReferenceView]'),'2;1');\n"
      << "FILE_NAME(" << ifcStr(file) << ",'" << stamp << "',(''),(''),'" AK_APP_NAME " " << version() << "','" AK_APP_NAME "','');\n"
      << "FILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n"
      << w.data.str() << "ENDSEC;\nEND-ISO-10303-21;\n";
  std::ofstream f(path, std::ios::binary);
  if (!f) throw std::runtime_error("cannot write " + path);
  f << out.str();
  return rep;
}

}  // namespace ak::bim
