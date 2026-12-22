#include <akriti/geometry.hpp>
#include <akriti/python.hpp>

#include <doctest.h>

using namespace ak;

TEST_CASE("Python scripts build geometry in one undo step") {
  Document d;
  py::ScriptHost host(d);
  auto r = host.runString(R"(
plate = ak.box((0, 0, 0), (600, 400, 18))
for i in range(4):
    h = ak.cylinder((100 + i * 130, 200, -1), 17.5, 20)
    ak.difference(plate, [h])
ak.fillet(plate, 1.0)
ak.set_user_text(plate, "ProductCode", "P-7")
print("volume", round(ak.volume(plate)))
)");
  INFO(r.error);
  REQUIRE(r.ok);
  CHECK(r.output.find("volume") != std::string::npos);
  CHECK(d.objectCount() == 1);
  CHECK(d.get(d.objectIds()[0])->userText.at("ProductCode") == "P-7");
  CHECK(d.undoLabel() == "Script");
  d.undo();
  CHECK(d.objectCount() == 0);
}

TEST_CASE("Python errors are reported and roll back") {
  Document d;
  py::ScriptHost host(d);
  auto r = host.runString("ak.box((0,0,0),(1,1,1))\nak.sphere((0,0,0), -1)\n");
  CHECK_FALSE(r.ok);
  CHECK(r.error.find("radius") != std::string::npos);
  CHECK(d.objectCount() == 0);
}

TEST_CASE("typed commands from Python") {
  Document d;
  py::ScriptHost host(d);
  auto r = host.runString("ids = ak.run('Box 0,0 10,10 10')\nprint(len(ids), ak.kind(ids[0]))\n");
  INFO(r.error);
  REQUIRE(r.ok);
  CHECK(r.output.find("1 solid") != std::string::npos);
}

TEST_CASE("node-style evaluation with inputs and outputs") {
  Document d;
  py::ScriptHost host(d);
  std::map<std::string, std::string> out{{"result", ""}};
  auto r = host.runNode("result = width * 2 + 1", {{"width", "20"}}, out);
  INFO(r.error);
  REQUIRE(r.ok);
  CHECK(out["result"] == "41.0");
}
