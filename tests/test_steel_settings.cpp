// The component dialog's rules: what the defaults were, ticks, saved settings and old files.
#include "steel_helpers.hpp"
#include "temp_file.hpp"

#include <akriti/io.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/joint_settings.hpp>

#include <filesystem>

using namespace steeltest;

namespace {
std::string n(ObjectId id) { return " #" + std::to_string(id); }
const steel::JointData& dataOf(const Document& d, ObjectId id) { return *entity(d, id).as<steel::JointData>(); }
ObjectId endPlate(Frame& f) { return run(f.doc, "SteelConnect 144" + n(f.left) + n(f.beam)).front(); }
}  // namespace

TEST_CASE("a solve says what each blank field came to") {
  Frame f;
  const ObjectId j = endPlate(f);
  const steel::JointOutput out = steel::solveJoint(f.doc, j, dataOf(f.doc, j));
  REQUIRE(out.used.count("tp"));
  REQUIRE(out.used.count("d"));
  CHECK(out.used.at("tp") == std::to_string(int(steel::plateThickness(part(f.doc, made(f.doc, j, "plate")).profile))));
  CHECK(out.used.at("d") == std::to_string(int(entity(f.doc, made(f.doc, j, "bolts")).as<steel::BoltData>()->size)));
}

TEST_CASE("a change in the dialog is the change the command makes, and only the ticked fields") {
  Frame a, b;
  const ObjectId ja = endPlate(a), jb = endPlate(b);
  run(a.doc, "SteelModify" + n(ja) + " enter tp 20");
  CHECK(steel::applyToJoints(b.doc, {jb}, 144, {{"tp", "20"}, {"d", "24"}}, {"tp"}) == 1);
  CHECK(dataOf(a.doc, ja).values == dataOf(b.doc, jb).values);
  CHECK(part(a.doc, made(a.doc, ja, "plate")).profile == part(b.doc, made(b.doc, jb, "plate")).profile);
  CHECK(dataOf(b.doc, jb).values.count("d") == 0);
  // A ticked field with nothing in it goes back to the default; other numbers are left alone.
  CHECK(steel::applyToJoints(b.doc, {jb}, 141, {{"tp", "30"}}, {"tp"}) == 0);
  CHECK(steel::applyToJoints(b.doc, {jb}, 144, {}, {"tp"}) == 1);
  CHECK(dataOf(b.doc, jb).values.count("tp") == 0);
}

TEST_CASE("a plate of no thickness is left out, with nothing hanging on it") {
  Frame f;
  const ObjectId j = endPlate(f);
  steel::applyToJoints(f.doc, {j}, 144, {{"tp", "0"}}, {"tp"});
  CHECK(steel::ownedBy(f.doc, j, "plate") == kNoObject);
  for (ObjectId id : steel::steelObjects(f.doc)) {
    const auto& e = entity(f.doc, id);
    if (const auto* w = e.as<steel::WeldData>()) CHECK(f.doc.get(w->main));
    if (const auto* b = e.as<steel::BoltData>()) CHECK_FALSE(b->others.empty());
  }
}

TEST_CASE("saved settings go round, standard is never written, and the model keeps a copy") {
  Frame f;
  const std::string folder = (std::filesystem::temp_directory_path() / "akriti-test-joint-settings").generic_string();
  std::filesystem::remove_all(std::filesystem::path(folder));
  const steel::JointValues values{{"tp", "16"}, {"rows", "3"}};
  CHECK_THROWS(steel::saveSettings(folder, 144, "standard", values));
  CHECK_THROWS(steel::saveSettings(folder, 144, "../out", values));
  steel::saveSettings(folder, 144, "heavy", values);
  CHECK(steel::savedSettings(folder, f.doc, 144) == std::vector<std::string>{"standard", "heavy"});
  CHECK(steel::loadSettings(folder, f.doc, 144, "heavy") == values);
  CHECK(steel::loadSettings(folder, f.doc, 144, "standard").empty());
  steel::rememberSettings(f.doc, 144, "heavy", values);
  const std::string path = folder + "/model.akr";
  io::saveAkr(f.doc, path);
  Document again;
  io::loadAkr(again, path);
  std::filesystem::remove_all(std::filesystem::path(folder));
  // Another computer has no file of that name: the model's own copy serves.
  CHECK(steel::loadSettings(folder, again, 144, "heavy") == values);
  CHECK(steel::savedSettings(folder, again, 144) == std::vector<std::string>{"standard", "heavy"});
}

TEST_CASE("a model saved before the dialogs still opens") {
  Document d;
  io::loadAkr(d, std::string(AKRITI_TEST_DATA) + "/steel-old.akr");
  int joints = 0;
  for (ObjectId id : steel::steelObjects(d))
    if (const auto* j = entity(d, id).as<steel::JointData>()) {
      ++joints;
      CHECK(j->state == steel::JointData::Ok);
    }
  CHECK(joints == 2);
  CHECK(steel::project(d).jointSettings.empty());
}
