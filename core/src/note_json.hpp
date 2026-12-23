// Dimensions, text, hatches and annotation styles in Akriti's own file (internal to akriti_core).
#pragma once
#include <akriti/document.hpp>
#include <nlohmann/json.hpp>

namespace ak::notejson {
using json = nlohmann::json;
json annotation(const Annotation& a);
Annotation annotation(const json& j);           // annotation::resolve and drafting::build come after
void writeDrafting(json& j, const DraftingComponent& d);
void readDrafting(const json& j, DraftingComponent& d);
void writeState(json& j, const Document::State& s);
void readState(const json& j, Document& doc);
}  // namespace ak::notejson
