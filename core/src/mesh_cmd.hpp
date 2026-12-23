// What the mesh command files share. Internal to akriti_core.
#pragma once
#include <akriti/mesh.hpp>

#include "command_helpers.hpp"
#include "xform.hpp"

namespace ak::meshcmd {

using namespace cmdutil;
using Opt = OptionSpec;

inline bool isMesh(const Object& o) { return o.kind() == GeomKind::Mesh; }
inline bool meshable(const Object& o) { return isMesh(o) || hasFaces(o); }
inline MeshPtr meshOf(const Document& d, ObjectId id) {
  auto o = d.get(refObject(id));
  auto m = o ? mesh::of(o->shape) : nullptr;
  if (!m) throw GeometryError("object " + std::to_string(refObject(id)) + " is not a mesh");
  return m;
}
inline InputSpec meshes(const std::string& prompt = "Meshes") { return objs(prompt, isMesh); }
inline InputSpec parts(const std::string& prompt, InputSpec::MeshPart p, bool many = true) {
  InputSpec s = objs(prompt, isMesh, 1, many);
  s.meshPart = p;
  return s;
}
inline InputSpec keyed(InputSpec s, const std::string& key) {
  s.key = key;
  return s;
}
// Prompts one after the other, all with the same options.
inline CommandDef flow(CommandDef d, std::vector<Opt> options = {}) {
  for (std::size_t i = 0; i < d.inputs.size(); ++i) {
    if (d.inputs[i].key.empty()) d.inputs[i].key = "a" + std::to_string(i);
    d.inputs[i].options = options;
  }
  auto in = d.inputs;
  d.next = [in](const Answers& a) -> std::optional<InputSpec> {
    for (auto& s : in)
      if (!a.has(s.key)) return s;
    return std::nullopt;
  };
  return d;
}
inline NamedShape fresh(Mesh m, const char* tag = "mesh") {
  NamedShape s;
  s.shape = mesh::toShape(std::move(m));
  s.names = nameFresh(s.shape, nextTag(tag));
  return s;
}
inline void replaceMesh(CommandContext& c, ObjectId id, Mesh m) {
  auto o = c.doc().get(id);
  c.doc().replaceShape(id, mesh::toShape(std::move(m)), o->names);
}
// A piece of an object as one of its own, with the same layer, colour and name.
inline ObjectId addLike(CommandContext& c, ObjectId like, const TopoDS_Shape& s) {
  Object o = *c.doc().get(like);
  o.id = kNoObject, o.shape = s, o.names = nameFresh(s, nextTag("mesh")), o.history.reset();
  const ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}
inline std::string count(std::size_t n, const std::string& one, const std::string& many = "") {
  return std::to_string(n) + " " + (n == 1 ? one : many.empty() ? one + "s" : many);
}
// Picked parts by object, 0-based.
inline std::map<ObjectId, std::vector<int>> byObject(const std::vector<ObjectId>& refs) {
  std::map<ObjectId, std::vector<int>> out;
  for (auto r : refs) out[refObject(r)].push_back(refEdge(r) - 1);
  return out;
}
inline void addLines(CommandContext& c, const std::vector<std::vector<Vec3>>& lines, const char* tag) {
  for (auto l : lines) {
    const bool ring = l.size() > 3 && (l.front() - l.back()).length() < 1e-5;
    if (ring) l.pop_back();
    if (l.size() < 2) continue;
    auto s = l.size() == 2 ? geom::line(l[0], l[1]) : geom::polyline(l, ring);
    s.names = nameFresh(s.shape, nextTag(tag));
    c.addResult(s);
  }
}

}  // namespace ak::meshcmd
