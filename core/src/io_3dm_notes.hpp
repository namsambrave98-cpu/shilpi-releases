// Text, dimensions, leaders, dots, hatches and annotation styles through .3dm as Rhino's own
// kinds (internal to akriti_core; io_3dm.cpp calls these).
//
// What Rhino has no place for (an open-triangle arrow, a unit written after the figure) goes
// along as a small difference list in a user string: "where the file still says B, Akriti had
// A". So a file edited in Rhino in between keeps Rhino's changes.
#pragma once
#if AKRITI_HAVE_3DM
#include <akriti/document.hpp>

#include <memory>
#include "opennurbs_public.h"

#include <functional>
#include <vector>

namespace ak::notes3dm {

class Reader {
 public:
  // hatch: the name of the pattern of an index in the file.
  Reader(const ONX_Model& model, Document& doc, double modelScale, std::function<std::string(int)> hatch);
  ~Reader();
  // True when the geometry was an annotation or a hatch and is now in `o`. Throws std::exception when it is damaged.
  bool object(const ON_Geometry& g, const ON_3dmObjectAttributes* a, double scale, Object& o);
  void added(const ON_3dmObjectAttributes* a, ObjectId id);
  void finish();  // once every object is there: areas and fields that name other objects

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

class Writer {
 public:
  Writer(ONX_Model& model, const Document& doc, std::function<int(const std::string&)> hatch);
  ~Writer();
  // Null when the object is neither an annotation nor a hatch. `attr` gets what goes with it.
  ON_Object* geometry(const Object& o, ON_3dmObjectAttributes& attr, std::vector<ON_Object*>& more);
  ON_UUID uuid(ObjectId id);

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace ak::notes3dm
#endif
