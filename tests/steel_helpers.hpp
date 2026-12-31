// Shared by the Structural mode tests.
#pragma once

#include <akriti/commands.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>

#include <doctest.h>

#include <string>
#include <vector>

namespace steeltest {
using namespace ak;

inline std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
inline const steel::Entity& entity(const Document& d, ObjectId id) {
  const steel::Entity* e = steel::entityOf(d, id);
  REQUIRE(e);
  return *e;
}
inline const steel::PartData& part(const Document& d, ObjectId id) { return *entity(d, id).as<steel::PartData>(); }
inline double volume(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g);
  return g.Mass();
}
// Every object a joint made, by its key.
inline ObjectId made(const Document& d, ObjectId joint, const std::string& key) {
  const ObjectId id = steel::ownedBy(d, joint, key);
  CAPTURE(key);
  REQUIRE(id != kNoObject);
  return id;
}
inline const steel::JointData& joint(const Document& d, ObjectId id) { return *entity(d, id).as<steel::JointData>(); }

// Two ISMB300 columns 6 m apart and an ISMB250 beam between them at 4 m.
struct Frame {
  Document doc;
  ObjectId left, right, beam;
  Frame() {
    left = run(doc, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 0,0,0 enter").front();
    right = run(doc, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 6000,0,0 enter").front();
    beam = run(doc, "SteelBeam Profile=ISMB250 Depth=Behind 0,0,4000 6000,0,4000").front();
  }
};

}  // namespace steeltest
