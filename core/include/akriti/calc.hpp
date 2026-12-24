// Akriti core: the calculator of the command line. Any number, length, coordinate or angle
// may be a formula, as in Rhino: 10*sin(30degrees), 2m+5cm, 1-3/4, pi/2radians, 15d30'22".
#pragma once

#include <akriti/types.hpp>

#include <optional>
#include <string>

namespace ak::calc {

// A length in the file's unit. Parts may carry units of their own (2m, 5cm, 4', 6").
std::optional<double> length(const std::string& text, LengthUnit file);
// An angle in degrees. A plain number is degrees; d, degrees, radians, grads and d ' " are read.
std::optional<double> angle(const std::string& text);

}  // namespace ak::calc
