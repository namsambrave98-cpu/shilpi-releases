#include <akriti/later.hpp>

#include <akriti/mesh.hpp>
#include <akriti/work.hpp>

#include <BRepBuilderAPI_Copy.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>

#include <filesystem>
#include <stdexcept>
#include <unordered_map>

namespace ak::later {
namespace {

// Skeletons over the same surfaces and curves, with the triangles there are. What was one shape in several places
// stays one.
class Skeletons {
 public:
  Shape::Apart light;   // for those kept as numbers
  bool pieces = false;  // the shape in hand is a use of a block
  TopoDS_Shape of(const TopoDS_Shape& s) {
    if (s.IsNull() || mesh::of(s) || !TopExp_Explorer(s, TopAbs_FACE).More()) return s;
    const TopoDS_Shape bare = s.Located(TopLoc_Location()).Oriented(TopAbs_FORWARD);
    auto& kept = made_[s.TShape().get()];
    if (kept.second.IsNull()) kept = {bare, apart(bare)};
    TopoDS_Shape out = kept.second;
    out.Location(s.Location());
    out.Orientation(s.Orientation());
    return out;
  }

 private:
  TopoDS_Shape apart(const TopoDS_Shape& s) {
    // Uses of blocks, and objects with polygon meshes among their parts, are put together from whole pieces.
    if (s.ShapeType() == TopAbs_COMPOUND && (pieces || !mesh::mixed(s).empty())) {
      TopoDS_Compound all;
      BRep_Builder build;
      build.MakeCompound(all);
      for (TopoDS_Iterator i(s); i.More(); i.Next()) build.Add(all, of(i.Value()));
      return all;
    }
    return BRepBuilderAPI_Copy(s, false, true).Shape();
  }
  std::unordered_map<const void*, std::pair<TopoDS_Shape, TopoDS_Shape>> made_;  // the first keeps the key in use
};

ObjectPtr apart(const ObjectPtr& o, Skeletons& skeletons) {
  if (o->steel || o->shape.IsNull()) return o;  // steel is shown by polygon meshes, which nobody changes
  if (o->shape.flat()) {
    auto copy = std::make_shared<Object>(*o);
    copy->shape = o->shape.apart(skeletons.light);
    return copy;
  }
  skeletons.pieces = bool(o->block);
  const TopoDS_Shape own = skeletons.of(o->shape);
  if (own.IsSame(o->shape)) return o;
  auto copy = std::make_shared<Object>(*o);
  copy->shape = own;
  return copy;
}

}  // namespace

std::shared_ptr<Document> copyOf(const Document& doc) {
  auto to = std::make_shared<Document>();
  Skeletons skeletons;
  Document::State s = doc.state();
  for (auto& b : s.blocks) {
    auto def = std::make_shared<BlockDef>(*b);
    bool changed = false;
    for (auto& o : def->objects)
      if (ObjectPtr own = apart(o, skeletons); own != o) o = std::move(own), changed = true;
    if (changed) b = def;
  }
  std::vector<std::pair<ObjectId, ObjectPtr>> own;
  for (auto& [id, o] : s.objects) {
    work::check();
    if (ObjectPtr mine = apart(o, skeletons); mine != o) own.emplace_back(id, std::move(mine));
  }
  for (auto& [id, o] : own) s.objects.set(id, std::move(o));
  to->stand(std::move(s));
  to->peekView(doc.view());
  to->selectOnly({doc.selection().begin(), doc.selection().end()});
  return to;
}

std::string write(const Document& doc, const std::string& what, std::function<std::string(const Document&)> make) {
  if (work::canGoBehind()) {
    const std::shared_ptr<const Document> copy = copyOf(doc);
    if (work::behind(what, [copy, make] { return make(*copy); })) return what + "; you can go on working";
  }
  return make(doc);
}

void whole(const std::string& path, const std::function<void(const std::string& part)>& make) {
  namespace fs = std::filesystem;
  const fs::path to = fs::u8path(path);
  fs::path part = to.parent_path() / to.stem();
  part += ".part";
  part += to.extension();  // the ending says what kind of file it is
  const auto u = part.u8string();
  std::error_code ec;
  try {
    make(std::string(u.begin(), u.end()));
  } catch (...) {
    fs::remove(part, ec);
    throw;
  }
  fs::rename(part, to, ec);
  if (ec) fs::remove(to, ec), fs::rename(part, to, ec);
  if (ec) {
    std::error_code gone;
    fs::remove(part, gone);
    throw std::runtime_error("could not write " + path + ": " + ec.message());
  }
}

}  // namespace ak::later
