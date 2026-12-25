// Commands about the document and how single objects are shown: pictures laid in the model, an
// object's own display mode, the base point, user text of the document, a check of every object.
#include "xform.hpp"

#include <akriti/units.hpp>
#include <akriti/blocks.hpp>
#include <akriti/io.hpp>
#include <akriti/materials.hpp>
#include <akriti/pictures.hpp>
#include <akriti/mesh.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Face.hxx>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

#include <filesystem>
#include <fstream>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;
using Next = std::optional<InputSpec>;

namespace {
bool any(const Object& o) { return notEmpty(o) || o.annotation; }
std::string many(std::size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }
constexpr const char* kPicture = "Picture";   // user text on a picture: its file's name

Object pictureObject(Document& d, const std::string& file, const Plane& at, double width, bool self) {
  const std::string kept = keepPicture(d, file);
  auto bytes = pictureBytes(d, kept);
  const auto pic = bytes ? pictures::decode(*bytes) : std::nullopt;
  if (!pic || pic->width < 1 || pic->height < 1) throw GeometryError("that file is not a picture " AK_APP_NAME " can read");
  const int w = pic->width, h = pic->height;
  bool clear = false;
  for (std::size_t i = 3; i < pic->rgba.size() && !clear; i += 4) clear = pic->rgba[i] < 255;
  const double height = width * h / w;
  RenderMaterial m = newMaterial("Picture");
  m.name = std::filesystem::path(file).stem().string();
  m.unlit = self;
  TextureMap2D& t = m.slot(TexSlot::Color);
  t.on = true, t.pattern = TexturePattern::Image, t.image = kept, t.useAlpha = clear;
  t.projection = TexProjection::Channel, t.realSize = false, t.width = 1, t.height = 1;
  Object o;
  o.shape = geom::planeSurface(at, width, height).shape;
  o.names = nameFresh(o.shape, nextTag("picture"));
  o.layer = d.state().currentLayer;
  o.name = m.name;
  o.material = addMaterial(d, m);
  o.userText[kPicture] = std::filesystem::path(file).filename().string();
  o.plot.display = "Rendered";
  return o;
}
}  // namespace

void registerDocumentCommands(CommandRegistry& r) {
  {
    CommandDef d;
    d.name = "Picture", d.aliases = {"PictureFrame"}, d.group = "Surfaces", d.help = "Lay a picture (PNG or JPG) in the model, to draw over or to show";
    d.inputs = {text("Picture file"), pt("First corner"), pt("Width, or the corner beside it")};
    d.next = [](const Answers& a) -> Next {
      const std::vector<Opt> o{Opt::toggle("SelfIllumination", true)};
      if (!a.has("file")) return keyed(text("Picture file"), "file", o);
      if (!a.has("at")) return keyed(pt("First corner"), "at", o);
      if (!a.has("to")) {
        auto s = keyed(pt("Width, or the corner beside it"), "to", o);
        s.orNumber = true;
        return s;
      }
      return std::nullopt;
    };
    auto place = [](const Answers& a, const Plane& cp, double& width) {
      Plane p = cp;
      p.origin = a.point("at");
      if (a.isNumber("to")) return width = a.number("to"), p;
      const Vec3 d = xf::alongPlane(cp, a.point("to") - p.origin);
      width = d.length();
      if (width > 1e-9) p.xAxis = d / width, p.yAxis = cp.normal().cross(p.xAxis);
      return p;
    };
    d.preview = [place](CommandContext& c, CommandPreview& out) {
      if (!c.a().has("to")) return;
      double w = 0;
      const Plane p = place(c.a(), c.cplane(), w);
      out.lines.push_back({p.origin, p.origin + p.xAxis * w});
    };
    d.run = [place](CommandContext& c) {
      double w = 0;
      const Plane p = place(c.a(), c.cplane(), w);
      if (w < 1e-6) throw GeometryError("the picture needs a width");
      c.created.push_back(c.doc().add(pictureObject(c.doc(), c.a().text("file"), p, w, c.a().on("SelfIllumination"))));
    };
    add(r, d);
  }
  add(r, {"SelPicture", {}, "Select every picture", "Select", Persona::All, {}, [](CommandContext& c) {
            std::size_t n = 0;
            for (auto id : c.doc().objectIds())
              if (auto o = c.doc().get(id); o->userText.count(kPicture) && c.doc().isSelectable(*o)) c.doc().select(id), ++n;
            c.resultMessage = many(n, "picture") + " selected";
          }, false});
  add(r, {"SetObjectDisplayMode", {}, "Show some objects their own way in every view", "View", Persona::All,
          {objs("Objects", cuttable), choice("Display mode", {"UseView", "Wireframe", "Shaded", "Ghosted", "Rendered"}, "Ghosted")}, [](CommandContext& c) {
            const std::string m = c.text(1) == "UseView" ? "" : c.text(1);
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.plot.display = m;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"ClearAllObjectDisplayModes", {}, "Show every object as the view does", "View", Persona::All, {}, [](CommandContext& c) {
            std::size_t n = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (o->plot.display.empty() || o->userText.count(kPicture)) continue;
              Object x = *o;
              x.plot.display.clear();
              c.doc().replace(id, x), ++n;
            }
            c.resultMessage = many(n, "object") + " changed";
          }});
  add(r, {"Units", {"ChangeUnits"}, "Change the file's unit (mm, cm, m, in, ft), keeping sizes or keeping numbers", "Files", Persona::All,
          {text("Units: mm, cm, m, in or ft"), choice("ScaleModel", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            const auto to = unitFromName(c.text(0));
            if (!to) throw GeometryError("there is no unit called " + c.text(0) + "; use mm, cm, m, in or ft");
            units::change(c.doc(), *to, c.text(1) == "Yes");
            c.resultMessage = std::string("The file is in ") + unitName(*to);
          }});
  add(r, {"ModelBasepoint", {}, "The point other files place this one by when it is inserted as a block", "Files", Persona::All, {pt("Base point", "0,0")}, [](CommandContext& c) {
            const Vec3 p = c.point(0);
            char b[96];
            std::snprintf(b, sizeof b, "%.17g,%.17g,%.17g", p.x, p.y, p.z);
            c.doc().setNote("basepoint", b);
          }});
  add(r, {"SetDocumentUserText", {}, "Keep a key and a value with the document", "Files", Persona::All, {text("Key"), text("Value (- takes it off)")}, [](CommandContext& c) {
            if (c.text(1) == "-") c.doc().removeNote("text:" + c.text(0));
            else c.doc().setNote("text:" + c.text(0), c.text(1));
          }});
  add(r, {"GetDocumentUserText", {}, "Say what the document keeps under a key", "Files", Persona::All, {text("Key (Enter for every one)", "*")}, [](CommandContext& c) {
            std::size_t n = 0;
            for (auto& [k, v] : c.doc().state().notes)
              if (k.rfind("text:", 0) == 0 && (c.text(0) == "*" || k.substr(5) == c.text(0))) c.print(k.substr(5) + " = " + v), ++n;
            c.resultMessage = n ? many(n, "value") : "Nothing is kept under that key";
          }, false});
  add(r, {"ClearUndo", {}, "Forget the steps Undo could take back, to free memory", "General", Persona::All, {}, [](CommandContext& c) { c.doc().clearUndo(); }, false});
  auto audit = [](CommandContext& c) {
    std::size_t bad = 0, n = 0;
    c.doc().clearSelection();
    for (auto id : c.doc().objectIds()) {
      auto o = c.doc().get(id);
      ++n;
      std::string why;
      try {
        if (o->annotation || o->block) continue;
        if (o->shape.IsNull()) why = "has no shape";
        else if (auto m = mesh::of(o->shape)) {
          for (auto& f : m->f)
            for (int i = 0; i < 4 && why.empty(); ++i)
              if (f[i] < 0 || f[i] >= int(m->v.size())) why = "has faces without corners";
        } else if (!geom::isValid(o->shape)) why = "has a shape with faults";
        if (!c.doc().layer(o->layer)) why += (why.empty() ? "" : " and ") + std::string("is on a layer that is gone");
      } catch (const std::exception& e) {
        why = e.what();
      }
      if (!why.empty()) c.print("Object " + std::to_string(id) + (o->name.empty() ? "" : " (" + o->name + ")") + " " + why), ++bad, c.doc().select(id);
    }
    c.resultMessage = bad ? many(bad, "object") + " of " + std::to_string(n) + " with faults, now selected" : "Checked " + many(n, "object") + ": no faults";
  };
  add(r, {"Audit", {}, "Check every object of the document", "Files", Persona::All, {}, audit, false});
  add(r, {"Audit3dmFile", {}, "Check a file without opening it in place of this one", "Files", Persona::All, {text("File")}, [audit](CommandContext& c) {
            Document d;
            const auto rep = io::importFile(d, c.text(0));
            for (auto& w : rep.warnings) c.print(w);
            CommandContext x(d, c.cplane(), {}, [&c](const std::string& m) { c.print(m); });
            audit(x);
            c.resultMessage = x.resultMessage;
          }, false});
  add(r, {"ExportWithOrigin", {}, "Export objects with a point of your choice as the origin", "Files", Persona::All, {objs("Objects to export", any), pt("Point that becomes 0,0,0"), text("File")}, [](CommandContext& c) {
            Document d;
            d.editState("Copy", [&](Document::State& s) { s = c.doc().state(); });
            std::set<ObjectId> keep;
            for (auto id : c.objects(0)) keep.insert(refObject(id));
            for (auto id : d.objectIds())
              if (!keep.count(id)) d.remove(id);
            std::string ids;
            const Vec3 p = c.point(1);
            char from[120];
            std::snprintf(from, sizeof from, "%.17g,%.17g,%.17g 0,0,0", p.x, p.y, p.z);
            CommandSession::runLine(d, "Move all enter " + std::string(from));
            io::exportFile(d, c.text(2));
            c.resultMessage = "Exported " + many(keep.size(), "object");
          }, false});
  add(r, {"ExportBitmaps", {}, "Save the pictures kept in the document as files", "Files", Persona::All, {text("Folder")}, [](CommandContext& c) {
            namespace fs = std::filesystem;
            const fs::path dir = c.text(0);
            fs::create_directories(dir);
            std::size_t n = 0;
            std::map<std::string, std::string> saved;
            for (auto& [name, bytes] : c.doc().state().pictures) {
              const fs::path f = dir / fs::path(name).filename();
              std::ofstream out(f, std::ios::binary);
              out.write(bytes->data(), std::streamsize(bytes->size()));
              if (!out.good()) continue;
              ++n;
              saved[name] = fs::absolute(f).string();
            }
            // Painted on in another program, RefreshAllTextures reads them from there.
            if (saved != c.doc().state().pictureFiles)
              c.doc().editMaterials("Pictures saved", [&](Document::State& s) { for (auto& [k, v] : saved) s.pictureFiles[k] = v; });
            c.resultMessage = many(n, "picture") + " saved";
          }, false});
  add(r, {"ExtractWireframe", {}, "Curves where a wireframe view draws lines on surfaces and solids", "Curves", Persona::Model, {objs("Surfaces, solids or meshes", cuttable)}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              auto put = [&](const TopoDS_Shape& s) {
                Object x;
                x.shape = s, x.layer = o->layer, x.color = o->color;
                c.created.push_back(c.doc().add(x));
              };
              TopoDS_Shape s = o->shape;
              if (auto m = mesh::of(s)) s = mesh::toBrep(*m, true);
              for (auto& e : srf::dupEdges(s)) put(e);
              for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
                if (BRepAdaptor_Surface(TopoDS::Face(f.Current())).GetType() == GeomAbs_Plane) continue;
                try {
                  for (auto& e : srf::extractIsocurve(f.Current(), geom::centroid(f.Current()), "Both")) put(e);
                } catch (const std::exception&) {
                }
              }
            }
            c.resultMessage = many(c.created.size(), "curve");
          }});
}

}  // namespace ak
