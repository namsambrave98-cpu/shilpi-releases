#include "audit.hpp"
#include "probe.hpp"

#include <akriti/io.hpp>

using namespace audit;

namespace {
// Make a model, write it in one format, read it into an empty model and compare what arrived.
void roundTrip(const std::string& ext, const std::vector<std::string>& lines, bool exactVolume, bool curves) {
  std::string bad;
  try {
    Document a, b;
    for (auto& l : lines) CommandSession::runLine(a, l);
    const std::string path = "/tmp/audit-roundtrip." + ext;
    io::exportFile(a, path);
    io::importFile(b, path);
    auto measure = [](const Document& d, double& v, double& l, BBox& box, int& n) {
      v = l = 0, n = 0;
      for (auto id : d.objectIds()) {
        const auto o = d.get(id);
        ++n;
        v += std::abs(geom::volume(o->shape));
        if (o->kind() == GeomKind::Curve) l += geom::length(o->shape);
        box.add(geom::boundingBox(o->shape, true));
      }
    };
    double va, la, vb, lb;
    BBox xa, xb;
    int na, nb;
    measure(a, va, la, xa, na), measure(b, vb, lb, xb, nb);
    if (exactVolume && std::abs(va - vb) > 1e-2 * va + 1e-3) bad += " volume " + std::to_string(va) + " came back " + std::to_string(vb);
    if (curves && std::abs(la - lb) > 2e-2 * la + 1e-3) bad += " curve length " + std::to_string(la) + " came back " + std::to_string(lb);
    if (nb == 0) bad += " nothing came back";
    else if ((xa.min - xb.min).length() > 0.2 || (xa.max - xb.max).length() > 0.2) bad += " box moved";
    if (ext == "3dm" || ext == "akr" || ext == "step")
      if (na != nb) bad += " " + std::to_string(na) + " objects came back as " + std::to_string(nb);
    for (auto id : b.objectIds())
      if (!geom::isValid(b.get(id)->shape)) bad += " invalid geometry came back";
  } catch (const std::exception& e) {
    bad = e.what();
  } catch (const Standard_Failure& e) {
    bad = e.GetMessageString();
  }
  report("File round trip", ext + ": " + lines.front(), bad);
}
}  // namespace

void fileCases() {
  const std::string B = "Box 0,0 10,10 10";
  const std::vector<std::string> solids = {B, "Sphere 30,0,0 5", "Cylinder 50,0,0 5 10", "Torus 80,0,0 8 2"};
  const std::vector<std::string> curves = {"Line 0,20 10,20", "Circle 30,20 5", "Arc 50,20 55,25 60,20", "InterpCrv 70,20 75,26 80,18 90,20 enter", "Ellipse 110,20 8 4"};
  for (const char* ext : {"3dm", "akr", "step", "iges"}) roundTrip(ext, solids, true, false);
  for (const char* ext : {"3dm", "akr", "step", "iges", "dxf", "svg"}) {
    if (std::string(ext) == "svg" || std::string(ext) == "dxf") {   // written here, read back on the 2D screen
      try {
        Document a;
        for (auto& l : curves) CommandSession::runLine(a, l);
        io::exportFile(a, "/tmp/audit-curves." + std::string(ext));
        report("File export", std::string(ext) + " curves", "");
      } catch (const std::exception& e) {
        report("File export", std::string(ext) + " curves", e.what());
      }
      continue;
    }
    roundTrip(ext, curves, false, true);
  }
  roundTrip("stl", {"MeshBox 0,0 10,10 10"}, true, false);
  roundTrip("obj", {"MeshBox 0,0 10,10 10"}, true, false);
  roundTrip("ply", {"MeshBox 0,0 10,10 10"}, true, false);
  roundTrip("stl", solids, true, false);

  C("ExportWithOrigin", B, "ExportWithOrigin $1 enter 5,5,0 /tmp/audit-o.3dm", "n=0");
  C("ExportIFC", "Wall 0,0 1000,0 enter 230 3000", "ExportIFC /tmp/audit.ifc", "");
  C("ExportPDF", B + "; Sheet A3 Standard First", "ExportPDF /tmp/audit.pdf", "");
  C("-Layout", "", "-Layout P1 A3 Landscape 1 ThirdAngle", "");
  C("CopyLayout", "-Layout P1 A3 Landscape 0 ThirdAngle", "CopyLayout P1 P2", "");
  C("RenameLayout", "-Layout P1 A3 Landscape 0 ThirdAngle", "RenameLayout P1 Q", "");
  C("DeleteLayout", "-Layout P1 A3 Landscape 0 ThirdAngle", "DeleteLayout P1", "");
  C("-Print", "-Layout P1 A3 Landscape 1 ThirdAngle", "-Print /tmp/audit-p.pdf * PrintColor", "");
  C("-PrintView", B, "-PrintView /tmp/audit-v.pdf Top A4 Landscape 0 Hidden", "n=0");

  C("NewMaterial", "", "NewMaterial Metal Steel", "");
  C("RenderAssignMaterialToObjects", B, "RenderAssignMaterialToObjects $1 enter Steel", "");
  C("MaterialByLayer", B + "; RenderAssignMaterialToObjects $1 enter Steel", "MaterialByLayer $1 enter", "");
  C("AssignMaterialToFaces", B, "AssignMaterialToFaces $1.f(5,5,10) enter Teak", "");
  C("RemoveFaceMaterials", B + "; AssignMaterialToFaces $1.f(5,5,10) enter Teak", "RemoveFaceMaterials $1 enter", "");
  C("ApplyBoxMapping", B, "ApplyBoxMapping $1 enter Object", "");
  C("ApplyPlanarMapping", B, "ApplyPlanarMapping $1 enter Object", "");
  C("ApplyCylindricalMapping", B, "ApplyCylindricalMapping $1 enter Object", "");
  C("ApplySphericalMapping", B, "ApplySphericalMapping $1 enter Object", "");
  C("ApplySurfaceMapping", B, "ApplySurfaceMapping $1 enter 1", "");
  C("Unwrap", B, "Unwrap $1 enter enter", "");
  C("GrainDirection", "Box 0,0 100,40 10", "GrainDirection $1 enter Length", "");
  C("PointLight", "", "PointLight 0,0,50", "n=1");
  C("Spotlight", "", "Spotlight 0,0,0 500 0,0,100", "n=1");
  C("DirectionalLight", "", "DirectionalLight 0,0,100 0,0,0", "n=1");
  C("RectangularLight", "", "RectangularLight 0,0,50 100,100,50", "n=1");
  C("LinearLight", "", "LinearLight 0,0,50 100,0,50", "n=1");
  C("Purge", "", "Purge Purge", "");
  C("Audit", B, "Audit", "");
  C("SetDocumentUserText", "", "SetDocumentUserText Client Acme", "");
  C("GetDocumentUserText", "SetDocumentUserText Client Acme", "GetDocumentUserText Client", "out~Acme");
}
