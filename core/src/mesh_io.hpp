// Meshes in files: inside .akr, and as STL, OBJ and PLY. Internal to akriti_core.
#pragma once
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>

#include <nlohmann/json.hpp>

namespace ak::io::meshio {
nlohmann::json toJson(const Mesh& m);
Mesh fromJson(const nlohmann::json& j);
ImportReport importFile(Document& doc, const std::string& path, const std::string& ext);
void exportFile(const Document& doc, const std::string& path, const std::string& ext, const ExportOptions& opt);
}  // namespace ak::io::meshio
