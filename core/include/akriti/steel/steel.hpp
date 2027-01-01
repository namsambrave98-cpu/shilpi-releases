// Structural mode in the document: making and changing steel objects, and following changes.
#pragma once

#include <akriti/document.hpp>
#include <akriti/steel/model.hpp>

#include <string>
#include <vector>

namespace ak::steel {

inline constexpr const char* kLayerName = "Steel";

const Entity* entityOf(const Object& o);
const Entity* entityOf(const Document& doc, ObjectId id);
const PartData* partOf(const Document& doc, ObjectId id);

// Adds a steel object on the Steel layer. Its shape is made when the step is committed.
ObjectId add(Document& doc, Entity e, const std::string& name = "");
// Changes the numbers of a steel object.
void update(Document& doc, ObjectId id, const Entity& e);
Project project(const Document& doc);
void setProject(Document& doc, const Project& p);
std::string newGuid();
// In front of the guid of a copy until the undo step ends: the rest is the original's.
inline const std::string kCopyMark = "=";

// Called by the document when a step is committed: joints solve again, bolts drill their
// holes, and the shapes of what changed are made again.
void follow(Document& doc, const Document::State& before);

// Every steel object, in id order.
std::vector<ObjectId> steelObjects(const Document& doc);
std::vector<ObjectId> partIds(const Document& doc);  // members and plates
// The joints a part is an input of.
std::vector<ObjectId> jointsOf(const Document& doc, ObjectId part);
// The bolt groups that drill a part.
std::vector<ObjectId> boltGroupsOf(const Document& doc, ObjectId part);
ObjectId ownedBy(const Document& doc, ObjectId joint, const std::string& key);

// A copy of numbers moved by an affine map (p' = M p + t), as when an object is moved, turned
// or mirrored. Throws when the map would distort a steel object.
Entity mapped(const Entity& e, const double m[3][3], const Vec3& t);
// Every place and position, not the sizes of steel things, times f. For files from before steel was kept in
// millimetres whatever the model's unit.
Entity scaledPlaces(const Entity& e, double f);

}  // namespace ak::steel
