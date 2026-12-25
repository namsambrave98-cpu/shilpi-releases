// Materials, textures and texture mapping through .3dm (internal to akriti_core; io_3dm.cpp
// does the geometry and calls these).
//
// Each material goes out as one of Rhino's physically based materials, with its patterns as
// pictures kept inside the file, and with Akriti's own settings beside it, so that Akriti
// gets back exactly what it wrote. Settings changed in between by another program win.
#pragma once
#if AKRITI_HAVE_3DM
#include <akriti/document.hpp>
#include <akriti/materials.hpp>
#include "opennurbs_public.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ak::render3dm {

class Writer {
 public:
  // Adds the materials that layers and objects use, or all of them. Make it before the layers are written.
  Writer(ONX_Model& model, const Document& doc, bool all);
  ~Writer();
  // Material, mapping channels and, for a brep, the materials of single faces.
  void object(const Object& o, ON_3dmObjectAttributes& a, ON_Object* geometry);

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

class Reader {
 public:
  // Make it after the layers are read: they name their material, and get its id here.
  Reader(const ONX_Model& model, Document& doc, double modelScale);
  ~Reader();
  void object(const ON_3dmObjectAttributes& a, const ON_Geometry& g, Object& o);
  void instance(const ON_3dmObjectAttributes& a, Object& o);   // the use of a block
  std::vector<std::string> said() const;   // what was left out, for the report
  void rest();   // at the end: materials nothing uses

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace ak::render3dm
#endif
