// Task D: chosen layers shown in BIM as a grey, locked background (the plan, section 6). They go to
// Lapin as a linked DXF, which it draws and snaps to but never edits. The link is in the model only
// while the BIM screen is up: left there, its surfaces would come back to 3D as second copies.
#include <akriti/link/bim_make.hpp>

#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <locale>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;
constexpr const char* kNote = "bim.background";  // the chosen layers, one a line
constexpr const char* kName = "Design Studio background";
constexpr const char* kOldName = "Shilpi background";  // models from before the rename

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::string trimmed(const std::string& s) {
  const auto a = s.find_first_not_of(" \t\""), b = s.find_last_not_of(" \t\"");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// The chosen layers and the layers under them.
std::set<LayerId> chosen(const Document& doc) {
  std::set<LayerId> out;
  const auto names = bimBackgroundLayers(doc);
  for (auto& l : doc.state().layers) {
    const std::string path = doc.layerPath(l.id);
    for (auto& n : names)
      if (path == n || path.rfind(n + "::", 0) == 0) out.insert(l.id);
  }
  return out;
}

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}

std::string listed(const std::vector<std::string>& names) {
  std::string s;
  for (auto& n : names) s += (s.empty() ? "" : ", ") + n;
  return s;
}

// The layers of what is selected are offered, else those chosen before.
std::optional<InputSpec> askLayers(const Answers& a) {
  if (a.has("layers")) return std::nullopt;
  std::vector<std::string> picked;
  for (auto id : a.doc.selection())
    if (const auto o = a.doc.get(refObject(id)))
      if (const std::string p = a.doc.layerPath(o->layer); std::find(picked.begin(), picked.end(), p) == picked.end()) picked.push_back(p);
  if (picked.empty()) picked = bimBackgroundLayers(a.doc);
  InputSpec s;
  s.kind = InputKind::Text;
  s.key = "layers";
  s.prompt = "Layers to show in BIM as a locked background, separated by commas (None for no background)";
  s.defaultValue = picked.empty() ? "None" : listed(picked);
  return s;
}

void bimBackground(CommandContext& c) {
  Document& doc = c.doc();
  std::vector<std::string> names;
  std::stringstream in(c.a().text("layers"));
  for (std::string part; std::getline(in, part, ',');) {
    const std::string want = trimmed(part);
    if (want.empty() || lower(want) == "none") continue;
    const Layer* l = doc.layerByName(want);
    if (!l) throw std::runtime_error("there is no layer " + want);
    const std::string path = doc.layerPath(l->id);
    if (std::find(names.begin(), names.end(), path) == names.end()) names.push_back(path);
  }
  setBimBackgroundLayers(doc, names);
  c.resultMessage = names.empty() ? "BIM shows no background"
                                  : "BIM shows as a locked background: " + listed(names) + ". Open the BIM screen to see it.";
}

}  // namespace

std::vector<std::string> bimBackgroundLayers(const Document& doc) {
  std::vector<std::string> out;
  const auto it = doc.state().notes.find(kNote);
  if (it == doc.state().notes.end()) return out;
  std::stringstream in(it->second);
  for (std::string line; std::getline(in, line);)
    if (!line.empty()) out.push_back(line);
  return out;
}

void setBimBackgroundLayers(Document& doc, const std::vector<std::string>& layers) {
  std::string s;
  for (auto& l : layers) s += l + "\n";
  if (s.empty()) doc.removeNote(kNote);
  else doc.setNote(kNote, s);
}

std::string bimBackgroundDxf(const Document& doc) {
  const auto layers = chosen(doc);
  if (layers.empty()) return {};
  const double mm = units::mm(doc);
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(3);
  out << "0\nSECTION\n2\nENTITIES\n";
  std::size_t things = 0;
  auto point = [&](int code, double x, double y, double z) {
    out << 10 + code << '\n' << x << '\n' << 20 + code << '\n' << y << '\n' << 30 + code << '\n' << z << '\n';
  };
  for (auto& [id, o] : doc.state().objects) {
    if (!layers.count(o->layer) || o->hidden || o->annotation || o->space || o->userText.count(bim::kViewKey) || o->shape.IsNull()) continue;
    if (TopExp_Explorer(o->shape, TopAbs_FACE).More()) {
      const Triangles t = lapinTriangles(doc, *o);
      for (std::size_t i = 0; i + 2 < t.corners.size(); i += 3) {
        out << "0\n3DFACE\n8\nBackground\n";
        for (int k = 0; k < 4; ++k) {  // a triangle is a face whose last corner is said twice
          const std::size_t v = std::size_t(t.corners[i + std::size_t(std::min(k, 2))]) * 3;
          point(k, t.vertices[v], t.vertices[v + 1], t.vertices[v + 2]);
        }
        ++things;
      }
      continue;
    }
    for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge edge = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(edge)) continue;
      const BRepAdaptor_Curve curve(edge);
      const GCPnts_TangentialDeflection pts(curve, 0.1, 1.0 / mm);  // within a millimetre
      for (int i = 2; i <= pts.NbPoints(); ++i) {
        const gp_Pnt a = pts.Value(i - 1), b = pts.Value(i);
        out << "0\nLINE\n8\nBackground\n";
        point(0, a.X() * mm, a.Y() * mm, a.Z() * mm);
        point(1, b.X() * mm, b.Y() * mm, b.Z() * mm);
        ++things;
      }
    }
  }
  out << "0\nENDSEC\n0\nEOF\n";
  return things ? out.str() : std::string();
}

bool hideBimBackground(LapinEngine& lapin) {
  bool any = false;
  const json links = json::parse(lapin.call("doc.query", json{{"name", "link.list"}, {"args", json::object()}}.dump()), nullptr, false);
  if (!links.is_array()) return false;
  for (auto& l : links)
    if (const std::string name = l.value("name", ""); name == kName || name == kOldName) {
      execute(lapin, "link.unlink", {{"id", l.value("id", "")}});
      any = true;
    }
  return any;
}

bool showBimBackground(LapinEngine& lapin, const Document& doc) {
  hideBimBackground(lapin);
  const std::string dxf = bimBackgroundDxf(doc);
  if (dxf.empty()) return false;
  // The drawing goes into a plan: the site plan every project has, else the first plan there is.
  std::string view;
  for (auto& n : json::parse(lapin.nodes())) {
    if (!n.is_object() || n.value("type", json()) != "LapinView") continue;
    const json props = n.value("props", json::object());
    if (props.value("kind", "") != "plan") continue;
    if (view.empty() || props.value("site", "") == "situation") view = n.value("id", "");
  }
  if (view.empty()) throw std::runtime_error("this BIM model has no plan view to hold the background");
  const json made = execute(lapin, "drafting.importDxf",
                            {{"viewId", view}, {"data", base64(dxf.data(), dxf.size())}, {"name", std::string(kName) + ".dxf"},
                             {"units", "mm"}, {"flip", false}, {"link", true}});
  const std::string link = made.value("linkId", "");
  if (link.empty()) return false;
  execute(lapin, "link.update", {{"id", link}, {"halftone", true}});
  return true;
}

void registerBimBackgroundCommand() {
  CommandDef d;
  d.name = "BimBackground";
  d.help = "Choose the layers BIM shows as a grey, locked background, such as the site or a sculpture";
  d.group = "BIM";
  d.persona = Persona::All;
  d.run = bimBackground;
  InputSpec layers;
  layers.kind = InputKind::Text;
  layers.prompt = "Layers to show in BIM";
  layers.key = "layers";
  d.inputs = {layers};
  d.next = askLayers;
  CommandRegistry::instance().add(std::move(d));
}

}  // namespace ak::link
