// Layers, layouts, details and print settings in Akriti's own file (internal to akriti_core).
// Every key is optional when read, so older files open as they did.
#pragma once
#include <akriti/document.hpp>
#include <nlohmann/json.hpp>

namespace ak::plotjson {
using json = nlohmann::json;
json layer(const Layer& l);
Layer layer(const json& j);
void writeState(json& j, const Document::State& s);
void readState(const json& j, Document& doc);   // after the layers
void writeObject(json& j, const Object& o);
void readObject(const json& j, Object& o);
json detail(const DetailView& d);
DetailView detail(const json& j);
json states(const std::vector<LayerState>& v);
std::vector<LayerState> states(const json& j);
}  // namespace ak::plotjson
