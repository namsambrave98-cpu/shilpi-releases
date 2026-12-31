// The Tekla keys of the Structural screen, and what is typed beside the pointer.
#include <doctest.h>

#include <akriti/steel/keys.hpp>
#include "steel_helpers.hpp"

#include <set>
#include <string>

using namespace ak::steel;

TEST_CASE("every key is on the list once, and says something or runs something") {
  std::set<std::string> seen;
  for (const Key& k : keys()) {
    CAPTURE(k.chord);
    CHECK(seen.insert(k.chord).second);
    CHECK(std::string(k.about).size() > 1);
    CHECK((std::string(k.command).empty() != std::string(k.message).empty()));
    CHECK(keyFor(k.chord) == &k);
  }
}

TEST_CASE("no key a Tekla user presses falls through to the program's own meaning") {
  REQUIRE(keyFor("Ctrl+Q"));
  CHECK(std::string(keyFor("Ctrl+Q")->command) == "SteelQuickLaunch");  // never Exit
  for (const char* chord : {"Ctrl+P", "Ctrl+H", "Ctrl+J", "Ctrl+R", "Ctrl+I", "Ctrl+B", "Ctrl+G", "Ctrl+K", "Ctrl+T", "Ctrl+U",
                            "Ctrl+E", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F11", "D", "S", "H", "O", "X", "Y", "Z",
                            "R", "A", "G", "P", "V", "F", "B", "Shift+C", "Shift+V", "Shift+H", "Shift+I", "Shift+P", "Shift+X",
                            "Alt+Enter", "Alt+Left", "Alt+Up", "Alt+Space", "Shift+Space", "PageUp", "PageDown"}) {
    CAPTURE(chord);
    CHECK(keyFor(chord));
  }
}

TEST_CASE("typed points: fifteen as meant, eight left alone") {
  const struct {
    const char *typed, *read;
  } good[] = {{"@6000,0", "r6000,0"},     {"@6000,0,4000", "r6000,0,4000"}, {"@-250,0", "r-250,0"},
              {"@3000<45", "r3000<45"},   {"$6000,0", "6000,0"},            {"$0,0,3500", "0,0,3500"},
              {"$-100,200", "-100,200"},  {"!6000,3000", "w6000,3000"},     {"!0,0,0", "w0,0,0"},
              {"6000", "6000"},           {"6000+250", "6000+250"},         {"6000,4000", "6000,4000"},
              {"6000<30", "6000<30"},     {"@20'6\",0", "r20'6\",0"},       {"-1500", "-1500"}};
  for (const auto& g : good) {
    CAPTURE(g.typed);
    CHECK(typedPoint(g.typed) == g.read);
  }
  // Words are not numbers: they reach the command as they were typed.
  for (const char* bad : {"", "@", "!", "@abc", "$x", "!world", "@6000,0 mm up", "Close"}) {
    CAPTURE(bad);
    CHECK(typedPoint(bad) == bad);
  }
}

TEST_CASE("an option that takes words keeps its spaces: the grid's X") {
  using ak::Document;
  using ak::CommandSession;
  Document d;
  CommandSession s(d);
  s.start("SteelGrid");
  s.feedText("X");
  CHECK(s.wantsOptionText());
  s.feedText("0 2*6000");
  CHECK_FALSE(s.wantsOptionValue());
  bool seen = false;
  for (const auto& o : s.options())
    if (o.name == "X") seen = o.value == "0 2*6000";
  CHECK(seen);
}
