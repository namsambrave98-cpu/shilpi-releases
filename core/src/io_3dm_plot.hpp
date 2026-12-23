// Layers, linetypes, section styles, print settings, layouts and details through .3dm
// (internal to akriti_core; io_3dm.cpp does the geometry and calls these).
#pragma once
#if AKRITI_HAVE_3DM
#include <akriti/document.hpp>
#include "opennurbs_public.h"

#include <map>
#include <memory>

namespace ak::plot3dm {

class Reader {
 public:
  // Reads the layer table, linetypes, hatch patterns, section styles and pages.
  Reader(const ONX_Model& model, Document& doc, double modelScale);
  ~Reader();
  int layers() const;
  // Details and clipping planes: makes the object and says true.
  bool object(const ON_Geometry& g, const ON_3dmObjectAttributes* a);
  // mm for one unit of an object's coordinates: page units on layouts.
  double scaleOf(const ON_3dmObjectAttributes* a) const;
  // Layer, colours, linetype, widths, section style, and the page it is on.
  void attributes(const ON_3dmObjectAttributes& a, Object& o) const;
  void added(const ON_3dmObjectAttributes* a, ObjectId id);
  std::string hatchName(int index) const;  // of a pattern in the file
  // What needs every object to be there: per-detail settings.
  void finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

class Writer {
 public:
  // Writes the tables and pages; layouts only when the whole document goes out.
  Writer(ONX_Model& model, const Document& doc, bool wholeDocument);
  ~Writer();
  int layerIndex(LayerId id) const;
  // Objects on pages, details included, that go out after the model's.
  std::vector<ObjectPtr> pageObjects() const;
  // Geometry for details and clipping planes; null for everything else.
  ON_Object* geometry(const Object& o) const;
  int hatchIndex(const std::string& name) const;  // of a pattern in the file, adding it when needed
  void attributes(const Object& o, ON_3dmObjectAttributes& a) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace ak::plot3dm
#endif
