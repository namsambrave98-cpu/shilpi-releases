// Akriti core: the parametric node graph (a directed acyclic graph).
//
// Nodes take numbers, points, text and shapes, and produce new ones. When a
// parameter changes, only the nodes downstream of it are recomputed. Shapes
// from nodes marked "bake" appear in the document as ordinary objects tagged
// with their node id, and are replaced in place on every update (one undo
// step), so the rest of the app treats them like anything else.
//
// A Python node lets a script take part: its inputs arrive as variables and
// the variables it sets become outputs.
#pragma once

#include <akriti/document.hpp>
#include <akriti/naming.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace ak::graph {

enum class PortType { Number, Point, Shape, Text, Any };
const char* portTypeName(PortType t);

struct Value;
using List = std::vector<Value>;
// A data tree, as in Grasshopper: branches of items, each under a path such as {0;2}.
using Path = std::vector<int>;
struct Branch;
struct Tree {
  std::vector<Branch> branches;
  std::size_t itemCount() const;
};
std::string pathText(const Path& p);  // "{0;2}"
struct Value {
  std::variant<std::monostate, double, Vec3, NamedShape, std::string, List, Tree> v;
  Value() = default;
  Value(double d) : v(d) {}
  Value(Vec3 p) : v(p) {}
  Value(NamedShape s) : v(std::move(s)) {}
  Value(std::string s) : v(std::move(s)) {}
  Value(List l) : v(std::move(l)) {}
  Value(Tree t) : v(std::move(t)) {}
  bool isTree() const { return std::holds_alternative<Tree>(v); }
  bool empty() const { return std::holds_alternative<std::monostate>(v); }
  bool isList() const { return std::holds_alternative<List>(v); }
  double number(double fallback = 0) const;
  Vec3 point() const;
  const NamedShape* shape() const;
  std::string text() const;
  std::string describe() const;  // "12.5", "(0, 0, 10)", "solid", "list of 4"
};

struct Branch {
  Path path;
  List items;
};
// Any value as a tree: a tree as it is, a list as one branch {0}, one item as a branch of one.
Tree asTree(const Value& v);
// Every item of a value, depth first (lists and trees flattened).
List flatItems(const Value& v);

struct PortSpec {
  std::string name;
  PortType type = PortType::Number;
  Value defaultValue;
};

class Graph;
struct Node;

struct EvalContext {
  const Node& node;
  std::vector<Value> inputs;   // one per input port, defaults filled in
  std::vector<Value> outputs;  // to be filled, one per output port
  Graph& graph;
};

struct NodeType {
  std::string name;      // "Box"
  std::string category;  // "Solids"
  std::string help;
  std::vector<PortSpec> inputs;
  std::vector<PortSpec> outputs;
  std::function<void(EvalContext&)> eval;
  bool mapsOverLists = true;  // evaluate once per item when a Shape/Number input receives a list
  bool treeAware = false;     // gets data trees as they are (tree tools); others are matched branch by branch
};

struct Node {
  std::uint64_t id = 0;
  std::string type;
  std::string label;
  std::map<int, Value> params;  // values of unconnected inputs (sliders, fields)
  std::string code;             // Python node source
  std::vector<std::string> scriptOutputs{"a"};  // Python node output names
  double x = 0, y = 0;          // position on the canvas
  bool bake = true;             // put resulting shapes into the document
  // results
  std::vector<Value> outputs;
  std::string error;
  std::string log;
  bool dirty = true;
  std::vector<ObjectId> baked;
};

struct Link {
  std::uint64_t fromNode = 0;
  int fromPort = 0;
  std::uint64_t toNode = 0;
  int toPort = 0;
  bool operator==(const Link&) const = default;
};

// The registry of node types.
class NodeLibrary {
 public:
  static NodeLibrary& instance();
  void add(NodeType t);
  const NodeType* find(const std::string& name) const;
  std::vector<const NodeType*> all() const;

 private:
  std::map<std::string, NodeType> types_;
};

class Graph {
 public:
  using PythonHook =
      std::function<bool(const std::string& code, const std::map<std::string, std::string>& in,
                         std::map<std::string, std::string>& out, std::string& log)>;

  std::uint64_t addNode(const std::string& type, double x = 0, double y = 0);
  void removeNode(std::uint64_t id, Document* doc = nullptr);
  bool connect(std::uint64_t fromNode, int fromPort, std::uint64_t toNode, int toPort);  // false if it would make a cycle
  void disconnect(std::uint64_t toNode, int toPort);
  void setParam(std::uint64_t node, int port, Value v);
  void setCode(std::uint64_t node, const std::string& code, const std::vector<std::string>& outputs);
  void markDirty(std::uint64_t node);

  Node* node(std::uint64_t id);
  const Node* node(std::uint64_t id) const;
  const std::map<std::uint64_t, Node>& nodes() const { return nodes_; }
  const std::vector<Link>& links() const { return links_; }
  const Link* linkInto(std::uint64_t toNode, int toPort) const;
  std::vector<PortSpec> inputsOf(const Node& n) const;
  std::vector<PortSpec> outputsOf(const Node& n) const;

  // Recompute dirty nodes in dependency order; bake shapes into `doc` (one undo step).
  // Returns the number of nodes evaluated.
  int evaluate(Document* doc);
  bool anyDirty() const;

  void setPythonHook(PythonHook h) { python_ = std::move(h); }
  const PythonHook& pythonHook() const { return python_; }

  std::string toJson() const;
  void fromJson(const std::string& text);

 private:
  std::vector<std::uint64_t> topoOrder() const;
  bool reaches(std::uint64_t from, std::uint64_t to) const;
  void bake(Node& n, Document& doc);

  std::map<std::uint64_t, Node> nodes_;
  std::vector<Link> links_;
  std::uint64_t nextId_ = 1;
  PythonHook python_;
};

void registerBuiltinNodes(NodeLibrary& lib);

}  // namespace ak::graph
