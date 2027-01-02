// Control-point editing, as Rhino's PointsOn: show the control points of curves and surfaces,
// click to pick them (Shift adds, Ctrl removes), drag to move them on the construction plane.
#include "app.hpp"

#include <Standard_Failure.hxx>

#include <akriti/mesh.hpp>
#include <akriti/annotation.hpp>
#include <akriti/cage.hpp>
#include <akriti/corners.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/history.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <TopoDS.hxx>
#include <TopoDS_TShape.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <set>
#include <sstream>
#include <cctype>
#include <cmath>

namespace ak::app {

namespace {
std::string lowerOf(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
}  // namespace

const App::CpCache* App::controlNet(ObjectId id) {
  auto o = doc_.get(id);
  if (!o) return nullptr;
  const void* key = o->shape.TShape().get();
  const bool corner = o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid;
  const bool edit = editPoints_.count(id) != 0 || corner || o->cage.has_value() || o->subd;  // no lines between them
  auto it = cpCache_.find(id);
  if (it != cpCache_.end() && it->second.tshape == key && it->second.edit == edit) return &it->second;
  CpCache c;
  c.tshape = key;
  c.edit = edit;
  try {
    if (const auto g = annotation::grips(*o); !g.empty()) {
      c.points = g, c.edit = true;
    } else if (o->subd) {
      c.points = o->subd->cage.v;
      c.links = subd::Net(o->subd->cage).edges;
    } else if (o->cage) {
      c.points = cage::points(*o);
    } else if (mesh::isMesh(o->shape)) {
      const auto m = mesh::of(o->shape);
      const mesh::Topology t(*m);
      for (int i : t.first) c.points.push_back(m->v[std::size_t(i)]);
      for (auto& e : t.edges) c.links.push_back({e.a, e.b});
    } else if (corner) {
      c.points = corners::of(o->shape);
    } else if (edit) {
      c.points = nurbs::editPoints(o->shape);
    } else {
      auto net = nurbs::controlPoints(o->shape);
      c.points = net.at;
      c.uCount = net.uCount, c.vCount = net.vCount;
      c.closedU = net.closedU, c.closedV = net.closedV;
    }
  } catch (const std::exception&) {
    return nullptr;
  }
  return &(cpCache_[id] = c);
}

// "PointsOn #3 #5" or "CurvatureGraph all": select the named objects, then run the bare command.
static std::string takeObjectArgs(Document& doc, const std::string& lowered) {
  std::stringstream ss(lowered);
  std::string head, tok;
  ss >> head;
  // Only these take objects here: "Zoom all" or "Hide all" mean something else.
  static const std::set<std::string> takes{"pointson", "editpton", "curvaturegraph", "showedges"};
  if (!takes.count(head)) return lowered;
  std::vector<ObjectId> ids;
  std::string settings;   // Name=Value, passed on with the command
  bool any = false;
  while (ss >> tok) {
    if (tok.find('=') != std::string::npos) {
      settings += " " + tok;
      continue;
    }
    any = true;
    if (tok == "all") {
      for (auto id : doc.objectIds())
        if (auto o = doc.get(id); o && doc.isSelectable(*o)) ids.push_back(id);
    } else if (tok.size() > 1 && tok[0] == '#' && tok.find('.') == std::string::npos) {
      try {
        ids.push_back(ObjectId(std::stoull(tok.substr(1))));
      } catch (const std::exception&) {
      }
    } else if (tok != "enter") {
      return lowered;  // not an object list: leave the line alone
    }
  }
  if (!any) return lowered;
  doc.clearSelection();
  for (auto id : ids)
    if (doc.get(id)) doc.select(id);
  return head + settings;
}

bool App::pointsCommand(const std::string& line) {
  std::string l = takeObjectArgs(doc_, lowerOf(line));
  while (!l.empty() && l.back() == ' ') l.pop_back();
  if (!cpSel_.empty() && session_.status() != CommandSession::Status::Collecting && pickedPointsCommand(l)) return true;
  if (l == "selu" || l == "selv" || l == "seluv" || l == "nextu" || l == "nextv" || l == "prevu" || l == "prevv" || l.rfind("addnext", 0) == 0 ||
      l.rfind("addprev", 0) == 0) {
    print("Pick a control point first (PointsOn shows them)");
    return true;
  }
  // With nothing picked, ask for the objects: click them, then Enter.
  if ((l == "pointson" || l == "editpton" || l == "solidpton") && doc_.selection().empty()) {
    wantPoints_ = l;
    print(std::string("Click the ") + (l == "editpton" ? "curves" : l == "solidpton" ? "solids or polysurfaces" : "objects") +
          " to show points for, then press Enter. Esc stops.");
    return true;
  }
  wantPoints_.clear();
  if (l == "editpton") {
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && !o->annotation && !hatching::isHatch(*o) && o->kind() == GeomKind::Curve && srf::hasControlPoints(o->shape))
        pointsOn_.insert(id), editPoints_.insert(id), ++n;
    print(n ? "Edit points on for " + std::to_string(n) + " curve" + (n == 1 ? "" : "s") + ". They lie on the curve; drag one and the curve goes through its new place."
            : "Select curves first, then EditPtOn");
    cpSel_.clear();
    doc_.clearSelection();
    return true;
  }
  if (l == "pointson") {
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && (o->annotation || hatching::isHatch(*o) ? !annotation::grips(*o).empty() : o->cage || o->subd || srf::hasControlPoints(o->shape))) pointsOn_.insert(id), editPoints_.erase(id), ++n;
    if (n == 0) print("Select curves, surfaces, cages, dimensions, text or hatches first, then PointsOn (F10). SolidPtOn shows the corners of solids and polysurfaces.");
    else print("Control points on for " + std::to_string(n) + " object" + (n == 1 ? "" : "s") +
               ". Click points to pick them (Shift adds), drag to move. PointsOff (F11) hides them.");
    doc_.clearSelection();
    return true;
  }
  if (l == "solidpton") {
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && !o->subd && (o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid)) pointsOn_.insert(id), editPoints_.erase(id), ++n;
    print(n ? "Corners on for " + std::to_string(n) + (n == 1 ? " object" : " objects") + ". Drag a corner and the faces around it follow." : "Select solids or polysurfaces first, then SolidPtOn");
    if (n) doc_.clearSelection();
    return true;
  }
  if (l == "pointsoff") {
    hiddenPoints_.clear();
    pointsOn_.clear();
    editPoints_.clear();
    cpSel_.clear();
    print("Control points off");
    return true;
  }
  return false;
}

// Changes the objects whose control points are picked, as one undo step.
void App::editPicked(const char* undo, const std::function<TopoDS_Shape(const Object&, const std::vector<int>&)>& edit, const Vec3* moved) {
  std::map<ObjectId, std::vector<int>> byObject;
  for (auto& [id, i] : cpSel_) byObject[id].push_back(i);
  Transaction t(doc_, undo);
  std::set<ObjectId> changed;
  for (auto& [id, idx] : byObject) {
    Object o = *doc_.get(id);
    if (!annotation::grips(o).empty()) {
      if (!moved) throw GeometryError("the points of text, dimensions and hatches can be moved, not deleted");
      annotation::moveGrips(doc_, o, {idx.begin(), idx.end()}, [&](const Vec3& p) { return p + *moved; });
      o.history.reset();
      doc_.replace(id, o);
      changed.insert(id);
      continue;
    }
    o.shape = edit(o, idx);
    if (corners::holds(o) ) o.names = nameFresh(o.shape, nextTag("corner"));
    o.history.reset();  // an output edited by hand no longer follows its inputs
    doc_.replace(id, o);
    changed.insert(id);
  }
  // What was made from these with history follows them.
  history::update(doc_, changed, [this](const std::string& m) { print(m); });
  annotation::refresh(doc_, changed);
}

bool App::pickedPointsCommand(const std::string& l) {
  std::stringstream ss(l);
  std::string cmd;
  ss >> cmd;
  const std::string count = std::to_string(cpSel_.size()) + " control point" + (cpSel_.size() == 1 ? "" : "s");
  // SelU, SelV and SelUV pick whole rows; Next, Prev, AddNext and AddPrev step to the neighbours.
  auto rows = [&](bool u, bool v) {
    std::set<std::pair<ObjectId, int>> out = cpSel_;
    for (auto& [id, k] : cpSel_)
      if (auto* n = controlNet(id); n && n->uCount) {
        for (int i = 0; u && i < n->uCount; ++i) out.insert({id, i * n->vCount + k % n->vCount});
        for (int j = 0; v && j < n->vCount; ++j) out.insert({id, k / n->vCount * n->vCount + j});
      }
    cpSel_ = out;
  };
  auto step = [&](int du, int dv, bool add) {
    std::set<std::pair<ObjectId, int>> out;
    if (add) out = cpSel_;
    for (auto& [id, k] : cpSel_)
      if (auto* n = controlNet(id)) {
        const int nu = n->uCount ? n->uCount : int(n->points.size()), nv = n->uCount ? n->vCount : 1;
        int i = k / nv + du, j = k % nv + dv;
        if (n->closedU) i = (i + nu) % nu;
        if (n->closedV) j = (j + nv) % nv;
        out.insert({id, i < 0 || i >= nu || j < 0 || j >= nv ? k : i * nv + j});
      }
    cpSel_ = out;
  };
  if (cmd == "selu" || cmd == "selv" || cmd == "seluv") {
    rows(cmd != "selv", cmd != "selu");
    print(std::to_string(cpSel_.size()) + " control points picked");
    return true;
  }
  for (bool add : {false, true})
    for (auto [name, d] : {std::pair{"next", 1}, std::pair{"prev", -1}})
      for (char way : {'u', 'v'})
        if (cmd == std::string(add ? "add" : "") + name + way) {
          step(way == 'u' ? d : 0, way == 'v' ? d : 0, add);
          return true;
        }
  // Move, Rotate, Scale, SetPt and the other transforms take the picked points in place of whole objects.
  if (const auto* def = CommandRegistry::instance().find(cmd); def && !def->inputs.empty() && def->inputs[0].takesParts) {
    std::vector<ObjectId> refs;
    for (auto& [id, i] : cpSel_)
      if (auto o = doc_.get(id); o && !editPoints_.count(id) && !o->cage && annotation::grips(*o).empty() && (o->subd || mesh::isMesh(o->shape) || !corners::holds(*o)))
        refs.push_back(vertexRef(id, i + 1));
    if (refs.empty()) return print("These points can be dragged or moved with the gumball, not by command"), true;
    doc_.clearSelection();
    session_.cplane = views_[activeView_].cam.cplane();
    session_.start(cmd);
    const auto before = session_.answered();
    session_.feedObjects(refs);
    if (session_.answered() == before) session_.enter();
    for (std::string t; ss >> t;) session_.feedText(t);
    return true;
  }
  if (cmd != "weight" && cmd != "moveuvn" && cmd != "delete") return false;
  for (auto& [id, i] : cpSel_)
    if (auto o = doc_.get(id); o && !annotation::grips(*o).empty()) {
      print("The points of text, dimensions and hatches are only for moving");
      return true;
    }
  for (auto& [id, i] : cpSel_)
    if (editPoints_.count(id)) {
      print("Edit points are only for moving. PointsOn shows the control points.");
      return true;
    }
  if (const auto o = doc_.get(cpSel_.begin()->first); o && o->subd) {
    if (cmd != "delete") return print("The points of a SubD have no weights and no surface directions of their own; drag them or use the gumball"), true;
    if (!doc_.selection().empty()) return false;
    subSel_.clear();
    for (auto& [id, i] : cpSel_) subSel_.push_back(vertexRef(id, i + 1));
    cpSel_.clear();
    return deleteSoftParts();
  }
  if (cmd != "delete") {
    // The model's own command, with the object and the picked points already given.
    const ObjectId id = cpSel_.begin()->first;
    if (cpSel_.rbegin()->first != id) {
      print("Pick control points of one object at a time for this");
      return true;
    }
    const auto* net = controlNet(id);
    doc_.clearSelection();
    session_.cplane = views_[activeView_].cam.cplane();
    session_.start(cmd);
    session_.feedObjects({id});
    for (auto& [o, i] : cpSel_)
      if (net && i < int(net->points.size())) session_.feedPoint(net->points[std::size_t(i)]);
    session_.enter();
    for (std::string t; ss >> t;) session_.feedText(t);
    return true;
  }
  try {
    // Curves lose the picked points; surfaces lose whole rows.
    editPicked("Delete control points", [](const Object& o, const std::vector<int>& picked) {
      const TopoDS_Shape& s = o.shape;
      if (o.cage || corners::holds(o)) throw GeometryError("the points of a cage and the corners of a solid can be moved, not deleted");
      if (mesh::isMesh(s)) throw GeometryError("mesh vertices can be moved here; DeleteMeshFaces takes faces away");
      const auto p = nurbs::controlPoints(s);
      std::set<int> gone;
      nurbs::Dir dir = nurbs::Dir::U;
      if (p.uCount) {
        std::set<int> us, vs;
        for (int k : picked) us.insert(k / p.vCount), vs.insert(k % p.vCount);
        if (us.size() * std::size_t(p.vCount) == picked.size()) gone = us;
        else if (vs.size() * std::size_t(p.uCount) == picked.size()) gone = vs, dir = nurbs::Dir::V;
        else throw GeometryError("on a surface, whole rows can be deleted; SelU or SelV picks the row");
      } else {
        gone.insert(picked.begin(), picked.end());
      }
      TopoDS_Shape r = s;
      for (int k : gone) r = nurbs::removeControlPoint(r, p.at[std::size_t(!p.uCount ? k : dir == nurbs::Dir::U ? k * p.vCount : k)], dir);
      return r;
    });
    cpSel_.clear();
    print("Deleted " + count);
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not change the control points: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Could not change the control points: ") + e.what());
  }
  return true;
}

bool App::displayModeCommand(const std::string& line) {
  std::string l = takeObjectArgs(doc_, lowerOf(line));
  while (!l.empty() && l.back() == ' ') l.pop_back();
  // Rhino's surface analysis views, for every view at once.
  auto analysis = [&](int a, const char* msg) {
    for (auto& v : views_) {
      v.opt.analysis = a;
      if (a) v.opt.shaded = true, v.opt.rendered = false;
    }
    print(msg);
    return true;
  };
  if (l == "zebra" || l.rfind("zebra ", 0) == 0) {
    // Zebra [Horizontal|Vertical] [Thin|Medium|Thick|stripes]
    float stripes = 14;
    bool vertical = false;
    std::stringstream ss(l.substr(5));
    for (std::string w; ss >> w;) {
      w = w.substr(w.find('=') == std::string::npos ? 0 : w.find('=') + 1);
      if (w == "vertical") vertical = true;
      else if (w == "thin") stripes = 28;
      else if (w == "thick") stripes = 7;
      else if (double n = std::atof(w.c_str()); n >= 2 && n <= 200) stripes = float(n);
    }
    const Vec3 across = vertical ? views_[activeView_].cam.cplane().xAxis : views_[activeView_].cam.cplane().normal();
    for (auto& v : views_)
      v.opt.analysisDir[0] = float(across.x), v.opt.analysisDir[1] = float(across.y), v.opt.analysisDir[2] = float(across.z),
      v.opt.zebraStripes = stripes;
    return analysis(1, "Zebra stripes on. Smooth joins show unbroken stripes. Zebra Vertical, Thin or Thick changes them; ZebraOff turns them off.");
  }
  if (l == "zebraoff" || l == "emapoff") return analysis(0, "Surface analysis off");
  if (l == "emap") return analysis(2, "Environment map on. EMapOff turns it off.");
  if (l.rfind("curvatureanalysis", 0) == 0 && l != "curvatureanalysisoff") {
    double radius = 50;
    std::stringstream ss(l.substr(17));
    double r = 0;
    if (ss >> r && r > 0) radius = r;
    for (auto& v : views_) v.opt.curvatureRed = float(1.0 / radius);
    char buf[160];
    std::snprintf(buf, sizeof buf,
                  "Curvature: blue is flat, then green and yellow, red where the radius is %g %s or tighter. "
                  "CurvatureAnalysis <radius> changes the scale.", radius, unitName(doc_.state().units));
    return analysis(4, buf);
  }
  if (l == "curvatureanalysisoff") return analysis(0, "Curvature colours off");
  if (l == "draftangleanalysis" || l.rfind("draftangleanalysis ", 0) == 0) {
    // DraftAngleAnalysis [angle | low high] [Direction=X|Y|Z|CPlane]; the pull direction is the construction plane's.
    const Plane cp = views_[activeView_].cam.cplane();
    Vec3 pull = cp.normal();
    std::vector<double> angles;
    std::stringstream ss(l.substr(18));
    for (std::string w; ss >> w;) {
      w = w.substr(w.find('=') == std::string::npos ? 0 : w.find('=') + 1);
      if (w == "x") pull = {1, 0, 0};
      else if (w == "y") pull = {0, 1, 0};
      else if (w == "z") pull = {0, 0, 1};
      else if (char* end = nullptr; true) {
        const double a = std::strtod(w.c_str(), &end);
        if (end != w.c_str() && a > -90 && a < 90) angles.push_back(a);
      }
    }
    const double low = angles.size() >= 2 ? std::min(angles[0], angles[1]) : angles.empty() ? -3 : -std::abs(angles[0]);
    const double high = angles.size() >= 2 ? std::max(angles[0], angles[1]) : angles.empty() ? 3 : std::abs(angles[0]);
    for (auto& v : views_)
      v.opt.analysisDir[0] = float(pull.x), v.opt.analysisDir[1] = float(pull.y), v.opt.analysisDir[2] = float(pull.z),
      v.opt.draftLow = float(low), v.opt.draftHigh = float(high);
    char buf[200];
    std::snprintf(buf, sizeof buf,
                  "Draft angle: green is above %g degrees, blue from %g to %g, red is below (undercut). "
                  "DraftAngleAnalysis <low> <high> changes the angles.", high, low, high);
    return analysis(3, buf);
  }
  if (l == "draftangleanalysisoff") return analysis(0, "Draft angle colours off");
  if (l == "showedges") {
    showNaked_ = true;
    edgesOn_.clear();   // the selected objects, or with nothing selected the whole model
    for (auto id : doc_.selection()) edgesOn_.insert(id);
    int naked = 0, nonManifold = 0;
    for (auto id : doc_.objectIds())
      if (auto o = doc_.get(id); o && doc_.isVisible(*o) && (edgesOn_.empty() || edgesOn_.count(id))) {
        const auto n = nurbs::countEdges(o->shape);
        naked += n.naked, nonManifold += n.nonManifold;
      }
    print(std::to_string(naked) + " naked edge" + (naked == 1 ? "" : "s") + " in magenta, " + std::to_string(nonManifold) +
          " non-manifold in orange. ShowEdgesOff hides them.");
    return true;
  }
  if (l == "showedgesoff") {
    showNaked_ = false;
    print("Naked edges hidden");
    return true;
  }
  if (l == "curvaturegraph" || l.rfind("curvaturegraph ", 0) == 0) {
    // All the graphs share one scale, so two curves can be compared. Scale and Density are percentages.
    bool set = false;
    std::stringstream ss(l);
    std::string tok;
    while (ss >> tok) {
      const auto eq = tok.find('=');
      if (eq == std::string::npos) continue;
      const double v = std::atof(tok.c_str() + eq + 1);
      if (tok.compare(0, eq, "scale") == 0 && v > 0) graphScale_ = std::clamp(v, 1.0, 100000.0), set = true;
      else if (tok.compare(0, eq, "density") == 0 && v > 0) graphDensity_ = std::clamp(v, 10.0, 800.0), set = true;
    }
    int n = 0;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Curve) curvatureOn_.insert(id), ++n;
    char now[80];
    std::snprintf(now, sizeof now, " Scale %g, density %g.", graphScale_, graphDensity_);
    if (n) print("Curvature graph on for " + std::to_string(n) + " curve(s)." + now + " CurvatureGraph Scale=200 changes them; CurvatureGraphOff hides it.");
    else if (set && !curvatureOn_.empty()) print(std::string("Curvature graph:") + now);
    else print("Select curves first, then CurvatureGraph");
    return true;
  }
  if (l == "curvaturegraphoff") {
    curvatureOn_.clear();
    print("Curvature graph off");
    return true;
  }
  if (l.rfind("setdisplaymode", 0) != 0) return false;
  auto& o = views_[activeView_].opt;
  std::string mode = l.size() > 14 ? l.substr(15) : "";
  if (mode.rfind("w", 0) == 0) o.shaded = false, o.rendered = false, o.xray = false;
  else if (mode.rfind("s", 0) == 0) o.shaded = true, o.rendered = false, o.xray = false;
  else if (mode.rfind("r", 0) == 0) o.shaded = true, o.rendered = true, o.xray = false;
  else if (mode.rfind("g", 0) == 0 || mode.rfind("x", 0) == 0) o.shaded = true, o.rendered = false, o.xray = true;
  else {
    print("SetDisplayMode Wireframe, Shaded, Rendered, Ghosted or XRay (for the active view)");
    return true;
  }
  return true;
}

std::vector<render::OverlayLine> App::curvatureOverlay() {
  std::vector<render::OverlayLine> out;
  if (showNaked_) {
    // Edges used by one face only, and by more than two, sampled as short lines. Cached per object revision.
    for (auto id : doc_.objectIds()) {
      auto o = doc_.get(id);
      if (!o || !doc_.isVisible(*o) || o->kind() == GeomKind::Curve || o->kind() == GeomKind::Point || (!edgesOn_.empty() && !edgesOn_.count(id))) continue;
      auto& cache = nakedCache_[id];
      if (cache.first != o->revision) {
        cache.first = o->revision;
        cache.second.clear();
        try {
          for (auto kind : {nurbs::EdgeKind::Naked, nurbs::EdgeKind::NonManifold})
            for (auto& e : nurbs::edgesOf(o->shape, kind)) {
              BRepAdaptor_Curve cc(TopoDS::Edge(e));
              const int N = cc.GetType() == GeomAbs_Line ? 1 : 60;
              gp_Pnt prev = cc.Value(cc.FirstParameter());
              for (int i = 1; i <= N; ++i) {
                gp_Pnt q = cc.Value(cc.FirstParameter() + (cc.LastParameter() - cc.FirstParameter()) * i / N);
                cache.second.push_back({Vec3{prev.X(), prev.Y(), prev.Z()}, Vec3{q.X(), q.Y(), q.Z()},
                                        kind == nurbs::EdgeKind::Naked ? Color{230, 0, 200} : Color{255, 130, 0}});
                prev = q;
              }
            }
        } catch (const std::exception&) {
        }
      }
      out.insert(out.end(), cache.second.begin(), cache.second.end());
    }
  }
  // One scale for every graph: the tallest tooth of them all is about a fifth of the largest curve's size.
  std::vector<std::vector<std::pair<Vec3, Vec3>>> combs;
  double tallest = 0, size = 0;
  for (auto it = curvatureOn_.begin(); it != curvatureOn_.end();) {
    auto o = doc_.get(*it);
    if (!o) {
      it = curvatureOn_.erase(it);
      continue;
    }
    try {
      combs.push_back(srf::curvatureComb(o->shape, int(std::lround(80 * graphDensity_ / 100)), 1.0));
      for (auto& [p, q] : combs.back()) tallest = std::max(tallest, (q - p).length());
      size = std::max(size, geom::boundingBox(o->shape, true).diagonal());
    } catch (const std::exception&) {
    }
    ++it;
  }
  const double k = (tallest > 1e-12 ? size * 0.2 / tallest : 1.0) * graphScale_ / 100;
  for (auto& comb : combs) {
    Vec3 prevTip;
    for (std::size_t i = 0; i < comb.size(); ++i) {
      Vec3 tip = comb[i].first + (comb[i].second - comb[i].first) * k;
      out.push_back({comb[i].first, tip, Color{200, 40, 160}});
      if (i) out.push_back({prevTip, tip, Color{200, 40, 160}});
      prevTip = tip;
    }
  }
  return out;
}

void App::pointsUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph,
                       bool hovered) {
  // Forget objects that are gone.
  for (auto it = pointsOn_.begin(); it != pointsOn_.end();)
    it = doc_.get(*it) ? std::next(it) : pointsOn_.erase(it);
  for (auto it = cpSel_.begin(); it != cpSel_.end();)
    it = pointsOn_.count(it->first) ? std::next(it) : cpSel_.erase(it);
  if (cpDrag_.view != index && cpDrag_.active) return;
  if (!cpDrag_.active) cpHover_ = false;
  if (pointsOn_.empty() || session_.status() == CommandSession::Status::Collecting) return;
  if (gumball_.active >= 0 || (gumball_.hover > Gumball::None && gumball_.hover != Gumball::Free && hovered)) return;

  ImGuiIO& io = ImGui::GetIO();
  ImVec2 m = io.MousePos;

  if (!cpDrag_.active && hovered) {
    // The control point under the cursor, if any.
    std::pair<ObjectId, int> best{kNoObject, -1};
    Vec3 bestP;
    double bd = 7.0 * uiPx();
    for (auto id : pointsOn_) {
      auto* net = controlNet(id);
      if (!net) continue;
      for (int i = 0; i < int(net->points.size()); ++i) {
        double sx, sy;
        if (hiddenPoints_.count({id, i}) || pointCulled(*net, i, v) || !v.cam.project(net->points[i], pw, ph, sx, sy)) continue;
        double d = std::hypot(p0.x + sx / scale - m.x, p0.y + sy / scale - m.y);
        if (d < bd) bd = d, best = {id, i}, bestP = net->points[i];
      }
    }
    cpHover_ = best.first != kNoObject;
    if (cpHover_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      bool picked = cpSel_.count(best) != 0;
      if (io.KeyCtrl) cpSel_.erase(best);
      else if (io.KeyShift) cpSel_.insert(best);
      else if (!picked) {
        cpSel_.clear();
        cpSel_.insert(best);
      }
      if (!io.KeyCtrl) {
        // Start a drag of the picked points on the construction plane through this point.
        Plane cp = v.cam.cplane();
        cpDrag_.active = true;
        cpDrag_.view = index;
        cpDrag_.anchor = bestP;
        cpDrag_.delta = {};
        cpDrag_.plane = Plane{bestP, cp.xAxis, cp.yAxis};
        cpDrag_.pressAt = m;
        activeView_ = index;
      }
    }
    // A click on empty space (no point) clears the picked points.
    if (!cpHover_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift && !io.KeyCtrl) cpSel_.clear();
  }
  if (!cpDrag_.active) return;
  cpHover_ = true;
  // hoverSnap_ already has snaps, ortho, the Tab lock and the elevator in it.
  if (io.KeyCtrl && !aids_.elevator && std::hypot(m.x - dragStart_.x, m.y - dragStart_.y) > 0) {
    aids_.elevator = hoverSnap_.point;
    aids_.elevatorAxis = v.cam.cplane().normal();
  } else if (!io.KeyCtrl && aids_.elevator) {
    aids_.elevator.reset();
  }
  cpDrag_.delta = hoverSnap_.point - cpDrag_.anchor;
  if (std::hypot(m.x - cpDrag_.pressAt.x, m.y - cpDrag_.pressAt.y) <= float(prefs_.pointDragThreshold) * 0.75f * uiPx()) cpDrag_.delta = {};
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    cpDrag_.active = false;
    if (cpDrag_.delta.length() < 1e-9) return;
    moveControlPointsBy(cpDrag_.delta, true);
    cpDrag_.delta = {};
  }
}

bool App::pickPointsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph) {
  if (pointsOn_.empty() || session_.status() == CommandSession::Status::Collecting) return false;
  std::set<std::pair<ObjectId, int>> in;
  for (auto id : pointsOn_) {
    const auto o = doc_.get(id);
    const auto* net = controlNet(id);
    if (!net || !o || !doc_.isSelectable(*o)) continue;
    for (int i = 0; i < int(net->points.size()); ++i) {
      double x, y;
      if (hiddenPoints_.count({id, i}) || pointCulled(*net, i, v) || !v.cam.project(net->points[std::size_t(i)], pw, ph, x, y)) continue;
      if (x >= std::min(x0, x1) && x <= std::max(x0, x1) && y >= std::min(y0, y1) && y <= std::max(y0, y1)) in.insert({id, i});
    }
  }
  if (in.empty()) return false;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl) {
    for (auto& p : in) cpSel_.erase(p);
  } else {
    if (!io.KeyShift) cpSel_.clear();
    cpSel_.insert(in.begin(), in.end());
  }
  return true;
}

// Move the picked control points by a vector, as one undo step.
void App::moveControlPointsBy(const Vec3& delta, bool say) {
  if (std::any_of(cpSel_.begin(), cpSel_.end(), [&](auto& p) { auto o = doc_.get(p.first); return o && o->subd; })) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(delta.x, delta.y, delta.z));
    changeParts("Move control points", [&](const Vec3& p) { return p + delta; }, t);
    return;
  }
  try {
    editPicked("Move control points", [&](const Object& o, const std::vector<int>& picked) {
      const TopoDS_Shape& s = o.shape;
      if (o.cage) return cage::movePoints(o, picked, delta);
      if (corners::holds(o)) return corners::move(s, picked, delta);
      const bool edit = editPoints_.count(o.id) > 0;
      if (!edit) return srf::moveControlPoints(s, picked, delta);
      TopoDS_Shape r = s;
      const auto p = nurbs::editPoints(s);
      for (int i : picked) r = nurbs::moveEditPoint(r, i, p[std::size_t(i)] + delta);
      return r;
    }, &delta);
    double d = delta.length();
    char buf[96];
    std::snprintf(buf, sizeof buf, "Moved %d point%s by %.3f %s", int(cpSel_.size()),
                  cpSel_.size() == 1 ? "" : "s", d, unitName(doc_.state().units));
    if (say) print(buf);
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not move the control points: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Could not move the control points: ") + e.what());
  }
}

// CullControlPolygon: points of a surface's net where it faces away from the viewer.
bool App::pointCulled(const CpCache& n, int i, const ViewPanel& v) const {
  if (!cullPoints_ || !n.uCount || n.edit) return false;
  const int nu = n.uCount, nv = n.vCount, a = i / nv, b = i % nv;
  auto p = [&](int u, int w) { return n.points[std::size_t(std::clamp(u, 0, nu - 1) * nv + std::clamp(w, 0, nv - 1))]; };
  const Vec3 z = (p(a + 1, b) - p(a - 1, b)).cross(p(a, b + 1) - p(a, b - 1));
  return z.dot(v.cam.perspective() ? p(a, b) - v.cam.eye() : v.cam.forward()) > 1e-9 * z.length();
}

void App::pointsDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                     std::uint32_t ph) {
  if (pointsOn_.empty()) return;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  bool dragging = cpDrag_.active && cpDrag_.delta.length() > 0;
  for (auto id : pointsOn_) {
    auto* net = controlNet(id);
    if (!net) continue;
    std::vector<Vec3> pts = net->points;
    if (dragging)
      for (auto& [sid, i] : cpSel_)
        if (sid == id && i < int(pts.size())) pts[i] = pts[i] + cpDrag_.delta;
    // Control polygon.
    ImU32 line = IM_COL32(90, 90, 110, 200);
    auto seg = [&](int a, int b) {
      ImVec2 qa, qb;
      if (proj(pts[a], qa) && proj(pts[b], qb)) dl->AddLine(qa, qb, line, 1.0f);
    };
    for (auto& e : net->links) seg(e[0], e[1]);
    if (net->edit) {  // these lie on the curve: nothing to connect
    } else if (net->uCount == 0) {
      for (int i = 0; i + 1 < int(pts.size()); ++i) seg(i, i + 1);
      if (net->closedU) seg(int(pts.size()) - 1, 0);
    } else {
      int nu = net->uCount, nv = net->vCount;
      for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
          if (j + 1 < nv) seg(i * nv + j, i * nv + j + 1);
          if (i + 1 < nu) seg(i * nv + j, (i + 1) * nv + j);
          if (net->closedV && j + 1 == nv) seg(i * nv + j, i * nv);
          if (net->closedU && i + 1 == nu) seg(i * nv + j, j);
        }
    }
    for (int i = 0; i < int(pts.size()); ++i) {
      ImVec2 q;
      if (hiddenPoints_.count({id, i}) || pointCulled(*net, i, v) || !proj(pts[i], q)) continue;
      bool sel = cpSel_.count({id, i}) != 0;
      float r = (sel ? 4.0f : 3.0f) * uiPx();
      dl->AddRectFilled({q.x - r, q.y - r}, {q.x + r, q.y + r}, sel ? IM_COL32(255, 220, 40, 255) : IM_COL32(250, 250, 250, 255));
      dl->AddRect({q.x - r - 1, q.y - r - 1}, {q.x + r + 1, q.y + r + 1}, IM_COL32(20, 20, 20, 255));
    }
  }
  (void)index;
}

}  // namespace ak::app
