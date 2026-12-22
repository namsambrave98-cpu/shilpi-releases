// Akriti core: persistent names for faces and edges.
//
// OpenCASCADE renumbers faces after every boolean or fillet, so anything that
// refers to "face 12" breaks. Akriti instead gives each face a name when it is
// created ("box#3.F2") and carries that name through later operations using
// the history OpenCASCADE reports (modified, generated, deleted). Edges and
// vertices are named by the faces that meet at them, which stays stable for
// as long as those faces do.
//
// The parametric graph and associative dimensions refer only to these names.
#pragma once

#include <TopoDS_Shape.hxx>

#include <memory>
#include <string>
#include <vector>

class BRepBuilderAPI_MakeShape;
class BRepTools_History;

namespace ak {

// Names of the faces of one shape, in TopExp::MapShapes(shape, TopAbs_FACE) order.
struct FaceNames {
  std::vector<std::string> faces;
  bool empty() const { return faces.empty(); }
  bool operator==(const FaceNames&) const = default;
};

// Fresh names for every face of a newly created shape: "<tag>.F1", "<tag>.F2", ...
FaceNames nameFresh(const TopoDS_Shape& shape, const std::string& tag);

// A shape that came out of an operation, with names for its faces.
struct NamedShape {
  TopoDS_Shape shape;
  FaceNames names;
};

// Carries face names from the inputs of an operation to its result.
//   - a face that survives unchanged keeps its name;
//   - a modified face keeps its name (with "/1", "/2" if it was split);
//   - a face generated from an edge or face gets "<tag>(<source name>)";
//   - anything else gets "<tag>.N1", "<tag>.N2", ...
FaceNames propagateNames(const std::vector<NamedShape>& inputs, const TopoDS_Shape& result,
                         BRepBuilderAPI_MakeShape* history, const std::string& tag);
FaceNames propagateNames(const std::vector<NamedShape>& inputs, const TopoDS_Shape& result,
                         const BRepTools_History* history, const std::string& tag);

// Name of an edge: the sorted names of its adjacent faces, e.g. "E[box#3.F1|box#3.F4]".
// Free edges (curves, open boundaries) get "E[<face>|free]" or "E<index>" for wires.
std::vector<std::string> edgeNames(const TopoDS_Shape& shape, const FaceNames& names);

// Find a face or edge by its persistent name. Returns a null shape if it no longer exists.
TopoDS_Shape findFace(const TopoDS_Shape& shape, const FaceNames& names, const std::string& name);
TopoDS_Shape findEdge(const TopoDS_Shape& shape, const FaceNames& names, const std::string& name);

// A short unique tag for an operation, e.g. "fillet#17".
std::string nextTag(const std::string& op);

}  // namespace ak
