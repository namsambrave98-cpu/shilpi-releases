// SubD cages to and from openNURBS (internal to akriti_core).
#pragma once
#if AKRITI_HAVE_3DM
#include <akriti/subd.hpp>

#include "opennurbs_public.h"

#include <optional>

namespace ak::subd3dm {
ON_SubD* write(const SubD& s);
std::optional<SubD> read(const ON_SubD& q, double scale);
}  // namespace ak::subd3dm
#endif
