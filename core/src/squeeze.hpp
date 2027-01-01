// Quick packing of a text that is kept in memory. Not a file format.
#pragma once

#include <cstddef>
#include <string>

namespace ak::io {

std::string squeeze(const std::string& text);                        // empty when it could not be packed
std::string unsqueeze(const std::string& packed, std::size_t size);  // empty when it is not `size` long

}  // namespace ak::io
