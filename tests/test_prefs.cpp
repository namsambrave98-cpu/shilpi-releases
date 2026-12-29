#include "../app/src/prefs.hpp"

#include <doctest.h>

#include <set>

using namespace ak::app;

TEST_CASE("prefs: every setting has its own key and its default is a value it takes") {
  std::set<std::string> keys;
  Prefs a, b;
  for (auto& f : prefFields()) {
    CHECK(keys.insert(f.key).second);
    CHECK_MESSAGE(setPrefText(b, f, prefText(a, f)), f.key);
  }
  CHECK(a == b);
}

TEST_CASE("prefs: kept in the settings file and read back") {
  Prefs a;
  a.colSelected = {1, 2, 3};
  a.startupCommands = "Zoom Extents\nGrid\\x";
  a.mode[3].ghost = 60;
  a.alertOn = true;
  std::map<std::string, std::string> kept;
  writePrefs(a, kept);
  for (auto& [k, v] : kept) CHECK(v.find('\n') == std::string::npos);
  Prefs b;
  readPrefs(b, kept);
  CHECK(a == b);
  resetPrefs(b, "Alerter");
  CHECK(!b.alertOn);
  CHECK(b.colSelected == Rgb{1, 2, 3});
  resetPrefs(b, "");
  CHECK(b == Prefs{});
}

TEST_CASE("prefs: values out of range are refused") {
  Prefs p;
  for (auto& f : prefFields()) {
    if (f.key == "alert.seconds") CHECK(!setPrefText(p, f, "0"));
    if (f.key == "colour.selected") CHECK(!setPrefText(p, f, "300,0,0"));
    if (f.key == "mouse.wheel") CHECK(!setPrefText(p, f, "7"));
    if (f.key == "gumball.tiplength") CHECK(!setPrefText(p, f, "big"));
  }
  CHECK(p == Prefs{});
}

TEST_CASE("prefs: never repeat takes ? and *") {
  CHECK(wildcardMatch("Sel*", "selall"));
  CHECK(wildcardMatch("?ox", "Box"));
  CHECK(!wildcardMatch("Box", "Boxes"));
  CHECK(listed("Box Sel*", "SelCrv"));
  CHECK(!listed("", "Box"));
}

TEST_CASE("prefs: settings from before Rendered had edges do not fill it with isocurves") {
  std::map<std::string, std::string> old;
  Prefs with;
  with.mode[2].isocurves = true;
  writePrefs(with, old);
  Prefs kept;
  readPrefs(kept, old);
  CHECK(kept.mode[2].isocurves);   // chosen since
  old.erase("mode.rendered.meshwires");
  Prefs p;
  readPrefs(p, old);
  CHECK(!p.mode[2].isocurves);
  CHECK(p.mode[2].edges);
  CHECK(p.mode[1].isocurves);
}
