// Shared pieces of the components: faces of a main part, plates, bolt groups, welds, cuts.
// Everything is worked in the parts' own frames, never in world axes, so a joint turns with
// its members.
#pragma once

#include <akriti/steel/component.hpp>
#include <akriti/steel/geometry.hpp>

#include <string>
#include <vector>

namespace ak::steel::joint {

Vec3 unit(const Vec3& v, const Vec3& otherwise = {1, 0, 0});

// The end of a secondary that meets the main part.
struct End {
  int which = 1;          // 0 start, 1 end
  Vec3 point;             // the section centre at that end
  Vec3 toMain;            // along the member, pointing into the joint
};
End endNear(const InputPart& s, const InputPart& main);
Vec3 centreAt(const InputPart& p, double along);  // section centre `along` mm from the start
double projectOn(const InputPart& p, const Vec3& q);  // how far along p's axis q lies

struct Face {
  Vec3 point;             // where the secondary's axis meets the face
  Vec3 normal;            // out of the main part, towards the secondary
  Vec3 up, across;        // in the face: up follows the secondary's height
  double thickness = 10;  // of the flange or web the face belongs to
  double width = 0;       // of the flange, or clear depth of the web
  bool web = false;       // a web face, between flanges
};
Face faceTowards(const InputPart& main, const InputPart& s, const End& e, JointOutput& out);

// A fitting that cuts `s` at a distance from the face.
Cut fitting(const InputPart& s, const End& e, const Vec3& onPlane, const Vec3& normal, const std::string& key);
// A rectangular plate about `centre` (its middle of thickness).
Entity plate(const Vec3& centre, const Vec3& up, const Vec3& across, const Vec3& normal, double height, double width, double t,
             const std::string& material, const std::string& name, double chamfer = 0);
// A plate from corners.
Entity plateFrom(const std::vector<Vec3>& corners, const Vec3& normal, double t, const std::string& material, const std::string& name);
// A short member along points, turned so that its section height runs along `yDir`.
Entity member(const Vec3& from, const Vec3& to, const Vec3& yDir, const std::string& profile, const std::string& material,
              const std::string& name);
BoltData boltsOf(const JointContext& c, double size, ObjectId boltTo, std::vector<ObjectId> others, const Vec3& origin,
                 const Vec3& xDir, const Vec3& normal, int nx, double px, int ny, double py, double cut);
Entity boltEntity(const BoltData& b);
Entity weldEntity(ObjectId main, std::vector<ObjectId> others, double size, const std::vector<std::pair<Vec3, Vec3>>& path,
                  bool site = false, bool around = false);
// The four sides of a rectangle, for weld beads.
std::vector<std::pair<Vec3, Vec3>> rectPath(const Vec3& centre, const Vec3& u, const Vec3& v, double du, double dv);

// Bolt and plate defaults by beam depth (our own table from the IS 800 spacing rules).
struct Defaults {
  double bolt = 20, pitch = 60, edge = 40, finT = 10, endT = 12;
  int rows = 3;
};
Defaults defaultsFor(double depth);
// Lowers the rows, then the bolt size, until they fit the clear depth.
void checkRows(const Defaults& d, double clear, JointOutput& out);
void fitRows(Defaults& d, double clear, JointOutput& out);
double stockPlate(double t);        // the next stock thickness
double filletFor(double a, double b);
// Edge and pitch rules; adds a note when broken.
void checkBoltRules(double d, double edge, double pitch, const std::string& where, JointOutput& out);
double clearWeb(const parts::Section& s);  // the flat of the web between the root radii

// A haunch cut from plates below a rafter, against the plane at its end. `cut` is where the
// rafter's axis meets that plane, `n` its normal towards the rafter, `along` and `ry` the
// rafter's direction away from it and its up. Keys start with `prefix`.
struct Haunch {
  double below = 0;          // how far it reaches under the rafter, along ry
  double flangeThickness = 0;
};
Haunch haunchBelow(const JointContext& c, JointOutput& out, const InputPart& raf, const Vec3& cut, const Vec3& n, const Vec3& along,
                   const Vec3& ry, const std::vector<ObjectId>& endPlate, const std::string& prefix);

// Notches the secondary clear of a main beam's flanges, where they would clash.
void notchClear(const JointContext& c, const InputPart& main, const InputPart& s, const End& e, const Face& f, double endFromFace,
                JointOutput& out, const std::string& keyPrefix);

}  // namespace ak::steel::joint
