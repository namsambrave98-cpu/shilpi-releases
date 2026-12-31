// Assemblies: parts held together by workshop welds and workshop bolts.
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <vector>

namespace ak::steel {

struct Assembly {
  ObjectId main = kNoObject;
  std::vector<ObjectId> parts;     // main first, then by id
  std::vector<ObjectId> bolts;     // workshop bolt groups inside it
  std::vector<ObjectId> welds;     // workshop welds inside it
};

std::vector<Assembly> assemblies(const Document& doc);
// Index into assemblies(doc) for each part.
std::map<ObjectId, std::size_t> assemblyIndex(const std::vector<Assembly>& all);

}  // namespace ak::steel
