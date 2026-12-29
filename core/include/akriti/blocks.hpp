// Akriti core: blocks. A block is a set of objects kept once in the document and used in many
// places; each use is one object. Its members keep their own layers, colours and materials.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak::blocks {

using Matrix = std::array<double, 12>;  // three rows of four: p' = M p + t
Vec3 apply(const Matrix& m, const Vec3& p);
Matrix then(const Matrix& first, const Matrix& next);
Matrix inverse(const Matrix& m);        // throws when it flattens
bool mirrored(const Matrix& m);
bool rigid(const Matrix& m);            // no scaling
Matrix onto(const Plane& p, double sx = 1, double sy = 1, double sz = 1, double degrees = 0);  // the world axes onto a plane

BlockPtr find(const Document& doc, int id);
BlockPtr find(const Document& doc, const std::string& name);  // any case; null when there is none
std::vector<BlockPtr> sorted(const Document& doc);
std::string freeName(const Document& doc, const std::string& base = "Block 01");
std::vector<ObjectId> uses(const Document& doc, int id);       // the uses placed in the model and on pages
int nestedUses(const Document& doc, int id);                   // uses inside other blocks
bool contains(const Document& doc, int outer, int inner);      // directly or deeper, or the same

// One object under a map: notes, hatches, meshes and blocks stay what they are.
Object placed(const Document& doc, const Object& o, const Matrix& m);

// Make a block, or give one with that name new contents. `objects` are in the model; `base` is
// the plane whose origin is the base point. Every use follows. Throws when it would hold itself.
int define(Document& doc, const std::string& name, const std::vector<Object>& objects, const Plane& base,
           const std::string& description = "", const std::string& url = "", const std::string& file = "");
int defineAt(Document& doc, const std::string& name, const std::vector<Object>& objects, const Matrix& at,
             const std::string& description = "", const std::string& url = "", const std::string& file = "");
void edit(Document& doc, int id, const std::function<void(BlockDef&)>& f);  // name, description, members
void remove(Document& doc, int id);     // with all its uses
void rebuild(Document& doc, const std::set<int>& changed);  // the shapes of the uses, after a definition changed

// Bring a block of another document in, with the blocks inside it and the layers they need. A block that is
// here already with the same contents is used; one with the same name and other contents gets a new name.
int bring(Document& doc, const Document::State& from, int id, std::map<int, int>& done);
LayerId bringLayer(Document& doc, const Document::State& from, LayerId id, const std::string& under = "");
// A whole file as a block. `linked`: remember the file, for update().
int fromFile(Document& doc, const std::string& path, const std::string& name, bool linked, bool reference = false);
void update(Document& doc, int id);     // read its file again

// Editing in place.
void beginEdit(Document& doc, ObjectId use);
void endEdit(Document& doc, bool keep);

Object use(const Document& doc, int id, const Matrix& at);  // to be added to the document
// Of an attached file or a linked block: only what reaches into a box (in the model), or all of it again.
constexpr const char* kLimit = "LimitReferenceModel";   // user text on the use
void limit(Document& doc, ObjectId use, const std::optional<BBox>& box);
// The words that each use of a block fills in for itself (its texts' attribute fields), each key once.
struct Attribute {
  std::string key, prompt, standard;
};
std::vector<Attribute> attributes(const Document& doc, int id);
// The members of a use where they are in the model. All the way down, or one level.
std::vector<Object> members(const Document& doc, const Object& use, bool deep);

// What is drawn for a use: every member down to the last, with the id, page and state of the use.
// Kept until the document's blocks change.
const std::vector<ObjectPtr>& drawn(const Document& doc, const Object& use);
// The objects seen from a place, with the uses of blocks taken apart as above.
std::vector<ObjectPtr> flat(const Document& doc, const ViewContext& view, bool visibleOnly = true);

}  // namespace ak::blocks
