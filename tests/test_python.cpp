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

#include <akriti/graph.hpp>

TEST_CASE("Python node inside the parametric graph") {
  Document d;
  py::ScriptHost host(d);
  graph::Graph g;
  g.setPythonHook([&](const std::string& code, const std::map<std::string, std::string>& in,
                      std::map<std::string, std::string>& out, std::string& log) {
    auto r = host.runNode(code, in, out);
    log = r.output + r.error;
    return r.ok;
  });
  auto n = g.addNode("Number");
  g.setParam(n, 0, 3.0);
  auto p = g.addNode("Python");
  // Grasshopper-style script: from a count, work out a spacing for a box array.
  g.setCode(p, "a = 600 / (x + 1)\nb = int(x)", {"a", "b"});
  g.connect(n, 0, p, 0);
  auto arr = g.addNode("Linear array");
  auto box = g.addNode("Box");
  g.setParam(box, 1, 20.0);
  g.setParam(box, 2, 20.0);
  g.setParam(box, 3, 20.0);
  g.node(box)->bake = false;
  g.connect(box, 0, arr, 0);
  g.connect(p, 1, arr, 1);
  g.connect(p, 0, arr, 2);
  g.evaluate(&d);
  INFO(g.node(p)->error);
  REQUIRE(g.node(p)->error.empty());
  CHECK(g.node(p)->outputs[0].number() == doctest::Approx(150));
  CHECK(d.objectCount() == 3);
}
