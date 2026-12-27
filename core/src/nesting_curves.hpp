// Inside the nester only: the search used for ribbons and for surface development sheets.
#pragma once

#include <akriti/nesting.hpp>

#include <vector>

namespace ak::nest {

// Whether these parts and settings are ones this search can take: one sheet size, any angle, no flipping,
// no part that belongs in the hole of another, everything fits.
bool curvesTake(const std::vector<Part>& parts, const Options& options);
// Ribbons when most parts are long strips of even width, else Surfaces.
Mode curvesKind(const std::vector<Part>& parts);
// `first` gives a whole layout to begin from, in so many seconds. `mode` is Ribbons or Surfaces.
Result nestCurves(const std::vector<Part>& parts, const Options& options, Mode mode, Result (*first)(const std::vector<Part>&, const Options&));

}  // namespace ak::nest
