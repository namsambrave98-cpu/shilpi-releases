// Cross sections, shared by steel, 3D and BIM. A section is a shape and a few sizes; it is
// named ("ISMB300", "HI400-10-15*200") and found in the catalogue or worked out from the name.
//
// Section coordinates: y is up the depth of the section, z across its width, with the
// origin at the middle of its box. A channel's web and an angle's standing leg are on -z.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ak::parts {

enum class Shape { I, Channel, Angle, Tee, Box, Pipe, Rod, Flat, Zed, Lipped };
const char* shapeName(Shape s);

struct Section {
  Shape shape = Shape::Flat;
  std::string name;
  double h = 0, b = 0;        // depth and width
  double tw = 0, tf = 0;      // web and flange thickness (angle, box, pipe, cold formed: tw is the wall)
  double b2 = 0, tf2 = 0;     // bottom flange when it differs
  double r1 = 0, r2 = 0;      // root and toe radius
  double slope = 90;          // degrees between web and the inner flange face (98: an 8 degree taper)
  double lip = 0;
  double mass = 0;            // kg/m from the catalogue; 0 = from the area
  double area = 0;            // mm2 from the catalogue; 0 = from the shape
  std::string pack;           // where it came from, empty when worked out from the name
  double bottomWidth() const { return b2 > 0 ? b2 : b; }
  double bottomThickness() const { return tf2 > 0 ? tf2 : tf; }
  bool operator==(const Section&) const = default;
};

double sectionArea(const Section& s);          // mm2
double massPerMetre(const Section& s);         // kg/m, steel
double paintPerMetre(const Section& s);        // m2 of surface per m

// One flat plate of the light shape: a web, a flange or a leg.
struct SlabSpec {
  double y = 0, z = 0;        // its corner in section coordinates
  bool flange = false;        // lies across (width along z, thickness along y); else stands (width along y)
  double width = 0, thick = 0;
  char face = 'v';            // the face name cutting machines use: v web front, o top, u bottom, h back
};
std::vector<SlabSpec> slabsOf(const Section& s);  // empty for pipes and rods

// The exact outline: corners in order, each rounded by r. The first loop is the outside.
struct Corner {
  double y = 0, z = 0, r = 0;
};
std::vector<std::vector<Corner>> outlineOf(const Section& s);

// Names as people type them: case, spaces and x/X/* do not matter.
std::string normalName(const std::string& s);
// A section worked out from its name (PL10*200, HI400-10-15*200, PD114.3*5 ...), or nothing.
std::optional<Section> parametric(const std::string& name);

// The sections that ship with the program and any added by the user.
class Catalogue {
 public:
  static Catalogue& instance();
  void add(Section s, const std::vector<std::string>& aliases = {});
  // A pack as written in library/steel: {"pack":..,"items":[..]}. Returns how many were read.
  std::size_t load(const std::string& json);
  // By name or alias, else from the name itself. Nothing when neither works.
  std::optional<Section> find(const std::string& name) const;
  std::vector<std::string> search(const std::string& text, std::size_t limit = 50) const;
  std::size_t size() const { return all_.size(); }
  const std::vector<Section>& all() const { return all_; }

 private:
  Catalogue();
  std::vector<Section> all_;
  std::map<std::string, std::size_t> byName_;
};

}  // namespace ak::parts
