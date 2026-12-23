// Where objects are: how one was moved since, found from its own points, so that places can be
// kept by name and construction planes can travel with an object.
#pragma once

#include <akriti/document.hpp>

#include <gp_Trsf.hxx>

#include <optional>
#include <string>
#include <vector>

namespace ak::positions {

std::vector<Vec3> marks(const Object& o);   // points that move with it, always in the same order
// The turn and shift that carries `from` onto `to`; empty when it was bent, scaled or changed.
std::optional<gp_Trsf> between(const std::vector<Vec3>& from, const std::vector<Vec3>& to);

// Named places, kept in the file. `ids` empty: every object.
void save(Document& doc, const std::string& name, const std::vector<ObjectId>& ids);
struct Restored {
  int moved = 0, changed = 0, gone = 0;     // changed: no longer the shape it was
};
Restored restore(Document& doc, const std::string& name);
bool forget(Document& doc, const std::string& name);
std::vector<std::string> names(const Document& doc);

}  // namespace ak::positions
