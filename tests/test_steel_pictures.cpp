// The dialog pictures: every component has them, made from its own shape.
#include "steel_helpers.hpp"

#include <akriti/steel/component.hpp>
#include <akriti/steel/picture.hpp>

#include <cmath>
#include <set>

using namespace steeltest;

TEST_CASE("every component has a picture with its fields on it, boxes apart") {
  for (const steel::ComponentDef& def : steel::components()) {
    CAPTURE(def.number);
    const auto pics = steel::pictures(def.number);
    REQUIRE_FALSE(pics.empty());
    std::set<std::string> keys;
    for (const steel::Picture& p : pics) {
      CAPTURE(p.tab);
      CHECK(p.lines.size() > 20);
      for (std::size_t i = 0; i < p.fields.size(); ++i) {
        const auto& f = p.fields[i];
        keys.insert(f.key);
        CAPTURE(f.key);
        CHECK(f.bx >= 0);
        CHECK(f.bx + steel::kPictureBoxWidth <= steel::kPictureWidth);
        CHECK(f.by >= 0);
        CHECK(f.by + steel::kPictureBoxHeight <= steel::kPictureHeight + 1);
        for (std::size_t k = i + 1; k < p.fields.size(); ++k) {
          const auto& g = p.fields[k];
          const bool over = std::fabs(f.bx - g.bx) < steel::kPictureBoxWidth && std::fabs(f.by - g.by) < steel::kPictureBoxHeight;
          CAPTURE(g.key);
          CHECK_FALSE(over);
        }
      }
    }
    CHECK(keys.size() == def.fields.size());
    CHECK(keys.size() >= 3);
  }
}

TEST_CASE("the sample each picture is solved on comes out without a failure") {
  for (const steel::ComponentDef& def : steel::components()) {
    CAPTURE(def.number);
    Document d;
    for (const std::string& line : steel::pictureSample(def.number)) run(d, line);
    int joints = 0;
    for (ObjectId id : steel::steelObjects(d))
      if (const auto* j = entity(d, id).as<steel::JointData>()) {
        ++joints;
        std::string notes;
        for (auto& s : j->notes) notes += s + " | ";
        CAPTURE(notes);
        CHECK(j->state != steel::JointData::Failed);
      }
    CHECK(joints == 1);
  }
}
