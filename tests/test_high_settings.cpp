// Command behaviour that the handover list marked High.
#include <akriti/commands.hpp>

#include <doctest.h>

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
