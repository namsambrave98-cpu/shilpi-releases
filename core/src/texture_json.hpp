// Materials and mappings as JSON, for .akr, .akm and .3dm (internal to akriti_core).
#pragma once
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>

#include <nlohmann/json.hpp>

#include <string>

namespace ak::texjson {

nlohmann::json material(const RenderMaterial& m);
RenderMaterial material(const nlohmann::json& j);
nlohmann::json mapping(const ObjectMapping& m);
std::shared_ptr<const ObjectMapping> mapping(const nlohmann::json& j);
nlohmann::json decal(const Decal& d);
Decal decal(const nlohmann::json& j);

// The document's materials and pictures, and one object's part.
void writeState(nlohmann::json& j, const Document::State& st);
void readState(const nlohmann::json& j, Document& doc);
void writeObject(nlohmann::json& jo, const Object& o);
void readObject(const nlohmann::json& jo, Object& o);

std::string toBase64(const std::string& bytes);
std::string fromBase64(const std::string& text);
// A shape as text and back (io.cpp).
std::string shapeText(const TopoDS_Shape& s);
TopoDS_Shape textShape(const std::string& t);

}  // namespace ak::texjson
