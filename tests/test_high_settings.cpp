// Command behaviour that the handover list marked High.
#include <akriti/commands.hpp>

#include <doctest.h>

#include <set>
#include <string>

using namespace ak;

TEST_CASE("Choices and numbers answered are settings that can be kept and taken up again") {
  forgetRememberedOptions();
  Document d;
  CommandSession::runLine(d, "Box 0,0 10,10 10");
  d.clearSelection();
  CommandSession user(d);
  user.start("Move #1 enter Vertical=Yes 0,0,0 0,0,5");
  REQUIRE(user.status() == CommandSession::Status::Done);
  const auto kept = rememberedSettings();
  REQUIRE(kept.count("last.option|Move|Vertical"));
  CHECK(kept.at("last.option|Move|Vertical") == "Yes");
  for (auto& [k, v] : kept) CHECK(k.find('=') == std::string::npos);
  forgetRememberedOptions();   // as at the next start of the program
  restoreRemembered(kept);
  restoreRemembered({{"snap.end", "1"}});   // other settings are no business of the commands
  d.selectOnly({1});
  user.start("Move");
  bool vertical = false;
  for (auto& o : user.options())
    if (o.name == "Vertical") vertical = o.value == "Yes";
  CHECK(vertical);
  user.cancel();
  forgetRememberedOptions();
}

namespace {
std::set<ObjectId> picked(Document& d, const std::string& line) {
  d.clearSelection();
  CommandSession s(d);
  s.start(line);
  if (s.status() != CommandSession::Status::Done) s.enter();
  REQUIRE(s.status() == CommandSession::Status::Done);
  std::set<ObjectId> out;
  for (auto id : d.objectIds())
    if (d.selection().count(id)) out.insert(id);
  return out;
}
ObjectId made(Document& d, const std::string& line) {
  d.clearSelection();
  return CommandSession::runLine(d, line).at(0);
}
}  // namespace

TEST_CASE("SelectionMode of the volume selections") {
  forgetRememberedOptions();
  Document d;
  const auto in = made(d, "Line 1,1 2,2"), across = made(d, "Line 5,5 50,5"), out = made(d, "Line 100,100 120,100");
  using Set = std::set<ObjectId>;
  CHECK(picked(d, "SelBox 0,0 SelectionMode=Window 10,10") == Set{in});
  CHECK(picked(d, "SelBox 0,0 SelectionMode=Crossing 10,10") == Set{in, across});
  CHECK(picked(d, "SelBox 0,0 SelectionMode=InvertWindow 10,10") == Set{out});
  CHECK(picked(d, "SelBox 0,0 SelectionMode=InvertCrossing 10,10") == Set{across, out});
  CHECK(picked(d, "SelVolumeSphere 0,0 SelectionMode=Crossing 10") == Set{in, across});
  forgetRememberedOptions();
}

TEST_CASE("SelChain can stop at a corner; MatchProperties copies only what is asked") {
  Document d;
  const auto a = made(d, "Line 0,0 10,0"), b = made(d, "Line 10,0 20,0"), c = made(d, "Line 20,0 20,10");
  using Set = std::set<ObjectId>;
  d.clearSelection();
  CHECK(picked(d, "SelChain ChainContinuity=Tangency #" + std::to_string(a)) == Set{a, b});
  CHECK(picked(d, "SelChain ChainContinuity=Position #" + std::to_string(a)) == Set{a, b, c});
  Object o = *d.get(a);
  o.color = Color{1, 0, 0}, o.material = "steel";
  d.replace(a, o);
  d.clearSelection();
  CommandSession s(d);
  s.start("MatchProperties #" + std::to_string(b) + " enter Color=No #" + std::to_string(a) + " No No");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK_FALSE(d.get(b)->color);
  CHECK(d.get(b)->material == "steel");
  forgetRememberedOptions();
}

TEST_CASE("Distance in another unit, with its angle; OffsetSubD both sides") {
  forgetRememberedOptions();
  Document d;
  std::string said;
  CommandSession s(d, [&](const std::string& m) { said = m; });
  s.start("Distance 0,0 Units=cm 30,40");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(said.find("Distance 5 cm") != std::string::npos);
  CHECK(said.find("angle 53.13 degrees") != std::string::npos);
  forgetRememberedOptions();
  const auto box = made(d, "SubDBox 0,0 20,20 20");
  d.clearSelection();
  s.start("OffsetSubD #" + std::to_string(box) + " enter BothSides=Yes Solid=No DeleteInput=Yes 2");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(d.objectCount() == 2);
  CHECK_FALSE(d.get(box));
  forgetRememberedOptions();
}
