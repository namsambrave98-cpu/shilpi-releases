// Texture mapping: how pictures and patterns are laid on an object.
//
// Every object with faces has a frame of its own, the axes a real-size texture is laid in.
// It is found from the part (its main face and edge) when the object is made and then
// moves, turns and mirrors with it, so wood grain turns with a plank. On top of that an
// object can have mapping channels like Rhino's: planar, box, cylindrical, spherical,
// surface, custom or unwrapped. A texture says which channel it uses.
//
// The conventions (which way u and v run on each side, what capped and divided mean)
// follow openNURBS's ON_TextureMapping, so mappings go through .3dm unchanged.
#pragma once

#include <akriti/document.hpp>
#include <akriti/materials.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/types.hpp>

#include <akriti/shape.hpp>
#include <TopoDS_Shape.hxx>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak {

enum class MappingType { Surface = 1, Planar = 2, Cylindrical = 3, Spherical = 4, Box = 5, Custom = 6, Unwrap = 20 };
const char* mappingTypeName(MappingType t);
std::optional<MappingType> mappingTypeFromName(const std::string& name);

// Unwrapped coordinates of one face: a triangle net over the face's surface parameters
// with a texture coordinate at each corner. Kept by parameter so it survives the face
// being meshed again, moved or trimmed.
// For a polygon mesh it is one piece of several faces: st then holds a face of the mesh
// and a corner of that face, both from 0.
struct UvFace {
  std::vector<float> st;             // surface parameters, 2 per corner
  std::vector<float> uv;             // texture coordinates, 2 per corner
  std::vector<std::uint32_t> tri;    // 3 per triangle
  int island = 0;                    // faces of one island move together
  bool operator==(const UvFace&) const = default;
};
struct UvLayout {
  std::vector<UvFace> faces;         // by face, TopExp order; of a mesh the pieces
  std::vector<std::string> names;    // of the faces, so that an edit that adds or takes some keeps the rest; may be empty
  std::vector<int> seams;            // edges cut (1-based)
  double mmPerUnit = 1000;           // real length of one unit of the layout
  bool operator==(const UvLayout& o) const { return faces == o.faces && seams == o.seams && mmPerUnit == o.mmPerUnit; }
};

struct TextureMapping {
  int channel = 1;
  MappingType type = MappingType::Surface;
  std::string name;
  // The mapping's shape: a plane, box, cylinder (about Z) or ball centred on `frame`.
  // A negative size.z marks a mirrored mapping.
  Plane frame;
  Vec3 size{1000, 1000, 1000};       // full width, depth, height, mm
  bool capped = true;                // box and cylinder: the ends are mapped too
  bool divided = false;              // each side its own part of the picture, instead of the whole picture on each
  bool uvw = false;                  // planar: w is the height over the plane, instead of 0
  bool ray = false;                  // project along the surface normal instead of to the closest point
  Vec3 offset, repeat{1, 1, 1}, rotation;  // applied to u, v, w afterwards
  std::shared_ptr<const UvLayout> layout;  // Unwrap
  TopoDS_Shape custom;               // Custom: the surface or mesh that gives the coordinates
};

// A picture stuck on an object, on top of its material. It is placed like a mapping: planar,
// cylindrical, spherical, or by the surface's own coordinates.
struct Decal {
  TextureMapping place;               // Planar: the frame's Z is the side the picture is seen from
  std::string image;                  // as in TextureMap2D::image
  double transparency = 0;            // 0..1
  bool on = true;
  enum Side { Forward, Backward, Both } side = Both;   // on faces turned the way the picture is seen from (round ones: outwards), the other way, or all
  double from = 0, to = 360;          // degrees round the axis the picture covers
  double low = -90, high = 90;        // Spherical: degrees of latitude
  Vec3 areaLow{0, 0, 0}, areaHigh{1, 1, 0};            // Surface: the part of u and v it covers
};

struct ObjectMapping {
  std::vector<TextureMapping> channels;
  Plane frame;                       // axes for real-size textures
  bool mirrored = false;             // the frame's Z runs the other way
  bool frameSet = false;             // set by hand (ApplyOcsMapping), so never worked out again
  std::vector<Vec3> ref;             // points of the shape this was last matched to
  const TextureMapping* channel(int n) const;
};

namespace mapping {

// Called by the document whenever an object is stored: works out the frame of a new
// object, and carries frame and channels along when the shape was moved, turned, scaled
// or mirrored since they were last matched.
void follow(Object& o);

// The same for a move that is known: where the x, y and z directions go, and the origin. `now` is the moved shape.
void carryAlong(ObjectMapping& m, std::vector<Decal>& decals, const TopoDS_Shape& now, const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& t);

// The frame a part gets by itself: its main flat face and longest straight edge, turned
// so it is as close to the world axes as it can be. World axes for parts without any.
Plane autoFrame(const TopoDS_Shape& s);
// The frame for textures with a grain: the object's frame with X along its longest side.
Plane grainFrame(const ObjectMapping& m, bool& mirrored);

// Texture coordinates of a point with a normal under a mapping (u, v, w), before and after
// the mapping's own offset, repeat and rotation. `side` gets 1..6 for boxes, 1..3 for
// cylinders. Surface, Custom and Unwrap need the mesh and are done by `coordinates`.
Vec3 evaluate(const TextureMapping& m, const Vec3& p, const Vec3& n, int* side = nullptr);
Vec3 adjust(const TextureMapping& m, const Vec3& uvw);
// Real size of one unit of u and v on a side, mm.
void unitSize(const TextureMapping& m, int side, double& mmU, double& mmV);

// Per mesh corner: coordinates 0..1 over each face's own surface and the same in mm.
struct SurfaceUv {
  std::vector<float> uv, mm;
};
SurfaceUv surfaceCoordinates(const TopoDS_Shape& s, const DisplayMesh& mesh);
SurfaceUv surfaceCoordinates(const Shape& s, const DisplayMesh& mesh);  // of one kept as numbers, with the mesh made of them
// Per mesh corner, for a Custom or Unwrap channel, before `adjust`.
std::vector<float> customCoordinates(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh);
std::vector<float> customCoordinates(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh);
// Final coordinates per mesh corner for any channel (2 per corner).
std::vector<float> coordinates(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh);
std::vector<float> coordinates(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh);

// Any mapping as coordinates kept with each face, as it lies on the mesh shown now.
std::shared_ptr<const UvLayout> baked(const TopoDS_Shape& s, const TextureMapping& m, const DisplayMesh& mesh);
std::shared_ptr<const UvLayout> baked(const Shape& s, const TextureMapping& m, const DisplayMesh& mesh);

// The shown mesh with a channel's final coordinates on it, as a mesh of its own: what a Custom mapping
// of another shape, or a file for another program, can be made of.
TopoDS_Shape asMesh(const TopoDS_Shape& s, const TextureMapping& m);

// Mappings that fit an object (or several), in given axes.
TextureMapping fit(MappingType t, const BBox& worldBox);
TextureMapping fit(MappingType t, const Plane& axes, const std::vector<Vec3>& points);
std::vector<Vec3> shapePoints(const TopoDS_Shape& s);  // enough points to measure it by

// Put a channel on an object (replacing that channel number), or take it off.
void setChannel(Document& doc, ObjectId id, const TextureMapping& m);
bool removeChannel(Document& doc, ObjectId id, int channel);

// A decal as a mapping whose 0..1 is just the picture, and as a texture laid once by it.
TextureMapping decalMapping(const Decal& d);
TextureMap2D decalTexture(const Decal& d);
// Stick a picture on an object, on top of those it has; or change and take off by number, from 0.
void addDecal(Document& doc, ObjectId id, const Decal& d);
void setDecals(Document& doc, ObjectId id, std::vector<Decal> all);

// Outline of a mapping's shape, for the widget (pairs of points).
std::vector<Vec3> outline(const TextureMapping& m);

}  // namespace mapping

// ---- unwrapping (unwrap.cpp) -------------------------------------------------------------------
namespace unwrap {

enum class Method { Conformal, AsRigidAsPossible };

struct Options {
  Method method = Method::AsRigidAsPossible;
  std::vector<int> seams;            // edges to cut (1-based); used unless automatic
  bool automatic = false;            // cut at sharp edges and where a part could not lie flat
  double sharpAngle = 35;            // degrees, automatic
  double gapMm = 5;                  // between islands
};
// Flatten all faces: islands are laid side by side at real size, then scaled together into
// the unit square. Throws GeometryError when there is nothing to unwrap.
UvLayout run(const TopoDS_Shape& s, const Options& opt);
// Lay the islands side by side again, inside the unit square, all at one scale.
void pack(UvLayout& l, double gap = 0.005);
// Several parts on one picture: their islands side by side, all at one scale.
void packTogether(const std::vector<UvLayout*>& all, double gap = 0.005);
// The corners of a layout that are one point of it: `of` has a number for each corner of each face.
struct Points {
  std::vector<std::vector<int>> of;
  std::vector<std::array<float, 2>> at;
  std::vector<int> island;
};
Points points(const UvLayout& l);
// Put points elsewhere.
void movePoints(UvLayout& l, const Points& p, const std::vector<int>& which, const std::function<void(float& u, float& v)>& f);
// Lay the islands flat again as little stretched as they go, with these points held where they are.
void relax(const TopoDS_Shape& s, UvLayout& l, const std::set<int>& pinned, const std::set<int>& islands = {});
// Largest stretch between the part and its layout (1 = none), and the area used.
struct Quality {
  double stretch = 1;
  double coverage = 0;
};
Quality quality(const TopoDS_Shape& s, const UvLayout& l);

}  // namespace unwrap

}  // namespace ak
