// How steel is kept in the document's JSON: each steel object's numbers under "steel" on the
// object, and the project's numbering, drawings and settings under a top key "steel".
// Shapes are never written: they are made again from the numbers.
#pragma once

#include <akriti/document.hpp>

#include <nlohmann/json.hpp>

namespace ak::steel {

void writeObject(nlohmann::json& jo, const Object& o);
void readObject(const nlohmann::json& jo, Object& o);
void writeState(nlohmann::json& j, const Document::State& st);
void readState(const nlohmann::json& j, Document& doc);

}  // namespace ak::steel
