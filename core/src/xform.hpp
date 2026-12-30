// Affine maps and the shared way transform commands move, copy and preview objects (internal).
#pragma once
#include "command_helpers.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak::xf {

using cmdutil::kPi;

// p' = M p + t
struct Map {
  double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  Vec3 t;
  Vec3 turn(const Vec3& v) const {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
  }
  Vec3 operator()(const Vec3& p) const { return turn(p) + t; }
  Map then(const Map& next) const;       // this first, then next
  double det() const;
  bool identity() const;
  // The same map as a rigid motion with one scale factor, when it is one.
  std::optional<gp_Trsf> similarity() const;

  static Map move(const Vec3& d);
  static Map rotate(const Vec3& centre, const Vec3& axis, double degrees);
  static Map scale(const Plane& axes, const Vec3& origin, double fx, double fy, double fz);
  static Map mirror(const Vec3& p, const Vec3& normal);
  static Map shear(const Vec3& origin, const Vec3& along, const Vec3& slide, double tangent);
  // Carries one frame onto another: x, y and z may have any length (they carry scale) and any handedness.
  static Map frames(const Vec3& o0, const Vec3& x0, const Vec3& y0, const Vec3& z0, const Vec3& o1, const Vec3& x1,
                    const Vec3& y1, const Vec3& z1);
  static Map planes(const Plane& from, const Plane& to);
  static Map of(const gp_Trsf& t);
};

// The shape under the map. A map that flattens (a scale of 0) works on points, curves and single surfaces.
// `asSplines` leaves a stretched shape as the kernel wrote it, without giving it its planes and lines
// back: a SubD finds its cage again by where the middle of each spline face went.
TopoDS_Shape apply(const TopoDS_Shape& s, const Map& f, bool asSplines = false);

// The object's box, kept until the object changes (previews ask for it at every mouse move).
BBox boxOf(const Document& doc, ObjectId id);
BBox boxOf(const Document& doc, const std::vector<ObjectId>& ids);
// Selected objects in units that stay together: each outermost group is one unit.
std::vector<std::vector<ObjectId>> units(const Document& doc, const std::vector<ObjectId>& ids);
// With Rigid, an object only moves as its own centre moves.
Map rigidOf(const Map& f, const Vec3& centre);

// One object under a map, in place or as a copy. Annotations and hatches are rebuilt to stay true.
ObjectId place(CommandContext& c, ObjectId id, const Map& f, const char* copyTag = nullptr);

// One placement of all the objects of a command.
struct Placement {
  Map map;
  bool rigid = false;
};
// Apply placements. In place there must be one; copies of grouped objects form new groups.
void run(CommandContext& c, const std::vector<ObjectId>& ids, const std::vector<Placement>& at, bool copy, const char* tag);
void show(CommandContext& c, CommandPreview& out, const std::vector<ObjectId>& ids, const std::vector<Placement>& at, bool copy = false);

// Gives new names to the groups of one set of copies.
class Regroup {
 public:
  explicit Regroup(Document& doc) : doc_(doc) {}
  void operator()(ObjectId copy);

 private:
  Document& doc_;
  std::map<std::string, std::string> fresh_;
};

// ---- pieces of flows
InputSpec keyed(InputSpec s, std::string key, std::vector<OptionSpec> options = {});
InputSpec objects(const std::string& prompt, int minCount = 1);
InputSpec accept(std::vector<OptionSpec> options, const std::string& prompt = "Press Enter to accept");  // key "accept"
// The last look before a result is made, with its options in a window too; `words` as in InputSpec.
InputSpec review(std::vector<OptionSpec> options, std::vector<std::string> words, const std::string& prompt);
OptionSpec copyOption(bool def = false);
bool rememberCopy();
void setRememberCopy(bool on);

// The plane a "Plane" option names: ActiveCPlane, 3Point, Object, FromView, WorldTop, WorldRight, WorldFront.
OptionSpec planeOption(const std::string& def = "ActiveCPlane");
std::optional<InputSpec> askPlane(const Answers& a);   // the points or the object it still needs
Plane planeAnswer(const Answers& a);

double angleOn(const Plane& p, const Vec3& from, const Vec3& to);  // degrees, counter-clockwise about the normal
Vec3 alongPlane(const Plane& p, const Vec3& v);                    // v without its part along the normal
std::string degrees(double a);

}  // namespace ak::xf

namespace ak {
// Objects, annotations and hatches under a warp, in place or as copies (transform_commands.cpp).
void warpObjects(CommandContext& c, const std::vector<ObjectId>& ids, const srf::Warp& w, bool copy, const char* tag);
// The same, or with `carried` each object moved and turned whole without bending (Rigid=Yes; review_commands.cpp).
void warpOrCarry(CommandContext& c, const std::vector<ObjectId>& ids, const srf::Warp& w, bool copy, bool carried, const char* tag);
void showWarpOrCarry(CommandContext& c, CommandPreview& out, const std::vector<ObjectId>& ids, const srf::Warp& w, bool carried);
}
