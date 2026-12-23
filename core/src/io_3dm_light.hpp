// Lights, the sun and the ground through .3dm (internal to akriti_core; io_3dm.cpp calls these).
#pragma once
#if AKRITI_HAVE_3DM
#include <akriti/document.hpp>

#include "opennurbs_public.h"

namespace ak::light3dm {
ON_Light* write(const Object& o, ON_3dmObjectAttributes& a);
bool read(const ON_Light& l, const ON_3dmObjectAttributes* a, double scale, Object& o);
void writeSettings(ONX_Model& m, const Document& doc);
void readSettings(const ONX_Model& m, Document& doc, double scale, bool hasLights);
}  // namespace ak::light3dm
#endif
