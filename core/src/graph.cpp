#include <akriti/geometry.hpp>
#include <akriti/graph.hpp>

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <queue>
#include <sstream>

namespace ak::graph {

using json = nlohmann::json;

const char* portTypeName(PortType t) {
  switch (t) {
    case PortType::Number: return "number";
    case PortType::Point: return "point";
    case PortType::Shape: return "shape";
    case PortType::Text: return "text";
    case PortType::Any: return "any";
  }
  return "?";
}

// ---- values ---------------------------------------------------------------------------------

std::size_t Tree::itemCount() const {
  std::size_t n = 0;
  for (auto& b : branches) n += b.items.size();
  return n;
}

std::string pathText(const Path& p) {
  std::string s = "{";
  for (std::size_t i = 0; i < p.size(); ++i) s += (i ? ";" : "") + std::to_string(p[i]);
  return s + "}";
}

Tree asTree(const Value& v) {
  if (auto* t = std::get_if<Tree>(&v.v)) return *t;
  Tree t;
  if (auto* l = std::get_if<List>(&v.v)) t.branches.push_back({{0}, *l});
  else if (!v.empty()) t.branches.push_back({{0}, List{v}});
  return t;
}

List flatItems(const Value& v) {
  List out;
  if (auto* l = std::get_if<List>(&v.v)) {
    for (auto& x : *l)
      for (auto& y : flatItems(x)) out.push_back(y);
  } else if (auto* t = std::get_if<Tree>(&v.v)) {
    for (auto& b : t->branches)
      for (auto& x : b.items)
        for (auto& y : flatItems(x)) out.push_back(y);
  } else if (!v.empty()) {
    out.push_back(v);
  }
  return out;
}

double Value::number(double fallback) const {
  if (auto* d = std::get_if<double>(&v)) return *d;
  if (auto* s = std::get_if<std::string>(&v)) {
    try {
      return std::stod(*s);
    } catch (...) {
    }
  }
  if (auto* l = std::get_if<List>(&v); l && !l->empty()) return l->front().number(fallback);
  if (auto* t = std::get_if<Tree>(&v); t && t->itemCount()) return flatItems(*this).front().number(fallback);
  return fallback;
}

Vec3 Value::point() const {
  if (auto* p = std::get_if<Vec3>(&v)) return *p;
  if (auto* d = std::get_if<double>(&v)) return {*d, *d, *d};
  if (auto* l = std::get_if<List>(&v); l && !l->empty()) return l->front().point();
  if (auto* t = std::get_if<Tree>(&v); t && t->itemCount()) {
    for (auto& b : t->branches)
      if (!b.items.empty()) return b.items.front().point();
  }
  return {};
}

const NamedShape* Value::shape() const {
  if (auto* s = std::get_if<NamedShape>(&v)) return s;
  if (auto* l = std::get_if<List>(&v); l && !l->empty()) return l->front().shape();
  if (auto* t = std::get_if<Tree>(&v))
    for (auto& b : t->branches)
      if (!b.items.empty()) return b.items.front().shape();
  return nullptr;
}

std::string Value::text() const {
  if (auto* s = std::get_if<std::string>(&v)) return *s;
  return describe();
}

std::string Value::describe() const {
  std::ostringstream os;
  os.precision(6);
  if (empty()) return "-";
  if (auto* d = std::get_if<double>(&v)) os << *d;
  else if (auto* p = std::get_if<Vec3>(&v)) os << "(" << p->x << ", " << p->y << ", " << p->z << ")";
  else if (auto* s = std::get_if<NamedShape>(&v)) os << geomKindName(classify(s->shape));
  else if (auto* t = std::get_if<std::string>(&v)) os << '"' << *t << '"';
  else if (auto* l = std::get_if<List>(&v)) os << "list of " << l->size();
  else if (auto* t = std::get_if<Tree>(&v))
    os << "tree: " << t->branches.size() << " branch" << (t->branches.size() == 1 ? "" : "es") << ", "
       << t->itemCount() << " item" << (t->itemCount() == 1 ? "" : "s");
  return os.str();
}

// ---- library -------------------------------------------------------------------------------

NodeLibrary& NodeLibrary::instance() {
  static NodeLibrary lib;
  static std::once_flag once;
  std::call_once(once, [] { registerBuiltinNodes(lib); });
  return lib;
}

void NodeLibrary::add(NodeType t) { types_[t.name] = std::move(t); }

const NodeType* NodeLibrary::find(const std::string& n) const {
  auto it = types_.find(n);
  return it == types_.end() ? nullptr : &it->second;
}

std::vector<const NodeType*> NodeLibrary::all() const {
  std::vector<const NodeType*> v;
  for (auto& [k, t] : types_) v.push_back(&t);
  return v;
}

// ---- graph -------------------------------------------------------------------------------

std::uint64_t Graph::addNode(const std::string& type, double x, double y) {
  const NodeType* t = NodeLibrary::instance().find(type);
  if (!t) throw std::invalid_argument("unknown node type " + type);
  Node n;
  n.id = nextId_++;
  n.type = type;
  n.label = type;
  n.x = x;
  n.y = y;
  for (std::size_t i = 0; i < t->inputs.size(); ++i) n.params[int(i)] = t->inputs[i].defaultValue;
  // Only geometry-making nodes bake by default.
  n.bake = std::any_of(t->outputs.begin(), t->outputs.end(), [](auto& p) { return p.type == PortType::Shape; });
  if (type == "Python") n.code = "a = x * 2";
  std::uint64_t id = n.id;
  nodes_[id] = std::move(n);
  return id;
}

void Graph::removeNode(std::uint64_t id, Document* doc) {
  auto it = nodes_.find(id);
  if (it == nodes_.end()) return;
  for (auto& l : links_)
    if (l.fromNode == id) markDirty(l.toNode);
  links_.erase(std::remove_if(links_.begin(), links_.end(), [&](auto& l) { return l.fromNode == id || l.toNode == id; }),
               links_.end());
  if (doc) {
    Transaction tx(*doc, "Delete node");
    for (auto oid : it->second.baked) doc->remove(oid);
  }
  nodes_.erase(it);
}

bool Graph::reaches(std::uint64_t from, std::uint64_t to) const {
  std::set<std::uint64_t> seen;
  std::vector<std::uint64_t> stack{from};
  while (!stack.empty()) {
    auto n = stack.back();
    stack.pop_back();
    if (n == to) return true;
    if (!seen.insert(n).second) continue;
    for (auto& l : links_)
      if (l.fromNode == n) stack.push_back(l.toNode);
  }
  return false;
}

bool Graph::connect(std::uint64_t fromNode, int fromPort, std::uint64_t toNode, int toPort) {
  if (!node(fromNode) || !node(toNode) || fromNode == toNode) return false;
  if (reaches(toNode, fromNode)) return false;  // would make a cycle
  disconnect(toNode, toPort);                   // an input takes one link
  links_.push_back({fromNode, fromPort, toNode, toPort});
  markDirty(toNode);
  return true;
}

void Graph::disconnect(std::uint64_t toNode, int toPort) {
  auto before = links_.size();
  links_.erase(std::remove_if(links_.begin(), links_.end(),
                              [&](auto& l) { return l.toNode == toNode && l.toPort == toPort; }),
               links_.end());
  if (links_.size() != before) markDirty(toNode);
}

void Graph::setParam(std::uint64_t id, int port, Value v) {
  if (auto* n = node(id)) {
    n->params[port] = std::move(v);
    markDirty(id);
  }
}

void Graph::setCode(std::uint64_t id, const std::string& code, const std::vector<std::string>& outs) {
  if (auto* n = node(id)) {
    n->code = code;
    n->scriptOutputs = outs.empty() ? std::vector<std::string>{"a"} : outs;
    markDirty(id);
  }
}

void Graph::markDirty(std::uint64_t id) {
  std::vector<std::uint64_t> stack{id};
  while (!stack.empty()) {
    auto n = stack.back();
    stack.pop_back();
    auto it = nodes_.find(n);
    if (it == nodes_.end() || (it->second.dirty && n != id)) continue;
    it->second.dirty = true;
    for (auto& l : links_)
      if (l.fromNode == n) stack.push_back(l.toNode);
  }
}

Node* Graph::node(std::uint64_t id) {
  auto it = nodes_.find(id);
  return it == nodes_.end() ? nullptr : &it->second;
}
const Node* Graph::node(std::uint64_t id) const {
  auto it = nodes_.find(id);
  return it == nodes_.end() ? nullptr : &it->second;
}

const Link* Graph::linkInto(std::uint64_t toNode, int toPort) const {
  for (auto& l : links_)
    if (l.toNode == toNode && l.toPort == toPort) return &l;
  return nullptr;
}

std::vector<PortSpec> Graph::inputsOf(const Node& n) const {
  if (n.type == "Python") {
    // Python nodes take x, y, z and an optional shape.
    return {{"x", PortType::Any, 0.0}, {"y", PortType::Any, 0.0}, {"z", PortType::Any, 0.0}};
  }
  auto* t = NodeLibrary::instance().find(n.type);
  return t ? t->inputs : std::vector<PortSpec>{};
}

std::vector<PortSpec> Graph::outputsOf(const Node& n) const {
  if (n.type == "Python") {
    std::vector<PortSpec> v;
    for (auto& o : n.scriptOutputs) v.push_back({o, PortType::Any, {}});
    return v;
  }
  auto* t = NodeLibrary::instance().find(n.type);
  return t ? t->outputs : std::vector<PortSpec>{};
}

std::vector<std::uint64_t> Graph::topoOrder() const {
  std::map<std::uint64_t, int> indeg;
  for (auto& [id, n] : nodes_) indeg[id] = 0;
  for (auto& l : links_) indeg[l.toNode]++;
  std::queue<std::uint64_t> q;
  for (auto& [id, d] : indeg)
    if (d == 0) q.push(id);
  std::vector<std::uint64_t> order;
  while (!q.empty()) {
    auto n = q.front();
    q.pop();
    order.push_back(n);
    for (auto& l : links_)
      if (l.fromNode == n && --indeg[l.toNode] == 0) q.push(l.toNode);
  }
  return order;
}

bool Graph::anyDirty() const {
  for (auto& [id, n] : nodes_)
    if (n.dirty) return true;
  return false;
}

namespace {
// Evaluate a node; inputs that carry lists are matched item by item (longest list wins).
void evalPlain(const NodeType& t, Node& n, const std::vector<Value>& inputs, Graph& g) {
  std::size_t count = 1;
  bool anyList = false;
  if (t.mapsOverLists)
    for (std::size_t i = 0; i < inputs.size(); ++i)
      if (inputs[i].isList()) {
        anyList = true;
        count = std::max(count, std::get<List>(inputs[i].v).size());
      }
  if (!anyList) {
    EvalContext ctx{n, inputs, std::vector<Value>(t.outputs.size()), g};
    t.eval(ctx);
    n.outputs = std::move(ctx.outputs);
    return;
  }
  std::vector<List> results(t.outputs.size());
  for (std::size_t k = 0; k < count; ++k) {
    std::vector<Value> one = inputs;
    for (auto& v : one)
      if (v.isList()) {
        // Copied out first: the item lives inside the list it replaces.
        const auto& l = std::get<List>(v.v);
        Value item = l.empty() ? Value() : l[std::min(k, l.size() - 1)];
        v = std::move(item);
      }
    EvalContext ctx{n, one, std::vector<Value>(t.outputs.size()), g};
    t.eval(ctx);
    for (std::size_t o = 0; o < ctx.outputs.size(); ++o) results[o].push_back(ctx.outputs[o]);
  }
  n.outputs.clear();
  for (auto& r : results) n.outputs.push_back(Value(std::move(r)));
}

// Grasshopper-style matching once any input is a tree: branch by branch (the last branch repeats for
// inputs with fewer), and inside a branch item by item (longest list). Nodes that take whole lists get
// each branch as a list. The output keeps the paths of the input with the most branches.
void evalMapped(const NodeType& t, Node& n, std::vector<Value> inputs, Graph& g) {
  if (t.treeAware) {  // tree nodes see the trees themselves
    EvalContext ctx{n, inputs, std::vector<Value>(t.outputs.size()), g};
    t.eval(ctx);
    n.outputs = std::move(ctx.outputs);
    return;
  }
  bool anyTree = false;
  for (auto& v : inputs) anyTree = anyTree || v.isTree();
  if (!anyTree) return evalPlain(t, n, inputs, g);
  std::vector<Tree> trees;
  std::size_t lead = 0, nb = 0;
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    trees.push_back(asTree(inputs[i]));
    if (trees.back().branches.size() > nb) nb = trees.back().branches.size(), lead = i;
  }
  std::vector<Tree> outs(t.outputs.size());
  for (std::size_t b = 0; b < nb; ++b) {
    std::vector<Value> branchIn(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
      auto& br = trees[i].branches;
      if (br.empty()) continue;  // unconnected input with no value
      branchIn[i] = Value(br[std::min(b, br.size() - 1)].items);
      // A branch of one item stands for the item itself (a slider value, one point).
      if (std::get<List>(branchIn[i].v).size() == 1 && !inputs[i].isTree() && !inputs[i].isList()) {
        Value only = std::get<List>(branchIn[i].v).front();  // copied out first: it lives inside what it replaces
        branchIn[i] = std::move(only);
      }
    }
    Node tmp = n;
    evalPlain(t, tmp, branchIn, g);
    for (std::size_t o = 0; o < outs.size() && o < tmp.outputs.size(); ++o) {
      Branch out{trees[lead].branches[b].path, {}};
      if (auto* sub = std::get_if<Tree>(&tmp.outputs[o].v)) {
        // A node that makes a tree from each branch: its branches go under this branch's path.
        for (auto& sb : sub->branches) {
          Branch nb2{out.path, sb.items};
          nb2.path.insert(nb2.path.end(), sb.path.begin(), sb.path.end());
          outs[o].branches.push_back(std::move(nb2));
        }
        continue;
      }
      if (auto* l = std::get_if<List>(&tmp.outputs[o].v)) out.items = *l;
      else if (!tmp.outputs[o].empty()) out.items.push_back(tmp.outputs[o]);
      outs[o].branches.push_back(std::move(out));
    }
  }
  n.outputs.clear();
  for (auto& tr : outs) n.outputs.push_back(Value(std::move(tr)));
}

void collectShapes(const Value& v, std::vector<NamedShape>& out) {
  if (auto* s = std::get_if<NamedShape>(&v.v)) out.push_back(*s);
  else if (auto* l = std::get_if<List>(&v.v))
    for (auto& i : *l) collectShapes(i, out);
  else if (auto* t = std::get_if<Tree>(&v.v))
    for (auto& b : t->branches)
      for (auto& i : b.items) collectShapes(i, out);
}
}  // namespace

void Graph::bake(Node& n, Document& doc) {
  std::vector<NamedShape> shapes;
  if (n.bake)
    for (auto& v : n.outputs) collectShapes(v, shapes);
  // Reuse the node's existing objects where possible so ids, layers and user text survive.
  std::vector<ObjectId> keep;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    if (i < n.baked.size() && doc.get(n.baked[i])) {
      doc.replaceShape(n.baked[i], shapes[i].shape, shapes[i].names);
      keep.push_back(n.baked[i]);
    } else {
      Object o;
      o.shape = shapes[i].shape;
      o.names = shapes[i].names;
      o.parametric = ParametricComponent{n.id};
      o.layer = doc.state().currentLayer;
      keep.push_back(doc.add(std::move(o)));
    }
  }
  for (std::size_t i = shapes.size(); i < n.baked.size(); ++i) doc.remove(n.baked[i]);
  n.baked = keep;
}

int Graph::evaluate(Document* doc) {
  int count = 0;
  std::unique_ptr<Transaction> tx;
  if (doc && anyDirty()) tx = std::make_unique<Transaction>(*doc, "Update graph");
  for (auto id : topoOrder()) {
    Node& n = nodes_.at(id);
    if (!n.dirty) continue;
    ++count;
    n.error.clear();
    n.log.clear();
    // Gather inputs: links first, then the node's own parameter values.
    auto ins = inputsOf(n);
    std::vector<Value> inputs(ins.size());
    bool upstreamFailed = false;
    for (std::size_t i = 0; i < ins.size(); ++i) {
      if (auto* l = linkInto(id, int(i))) {
        const Node* src = node(l->fromNode);
        if (src && !src->error.empty()) upstreamFailed = true;
        if (src && l->fromPort < (int)src->outputs.size()) inputs[i] = src->outputs[l->fromPort];
      } else {
        auto p = n.params.find(int(i));
        inputs[i] = p != n.params.end() ? p->second : ins[i].defaultValue;
      }
    }
    try {
      if (upstreamFailed) throw std::runtime_error("an input node failed");
      if (n.type == "Python") {
        if (!python_) throw std::runtime_error("Python is not available in this build");
        std::map<std::string, std::string> in, out;
        for (std::size_t i = 0; i < ins.size(); ++i) in[ins[i].name] = inputs[i].empty() ? "0" : inputs[i].text();
        for (auto& o : n.scriptOutputs) out[o] = "";
        std::string log;
        if (!python_(n.code, in, out, log)) throw std::runtime_error(log);
        n.log = log;
        n.outputs.clear();
        for (auto& o : n.scriptOutputs) {
          const std::string& s = out[o];
          try {
            std::size_t used = 0;
            double d = std::stod(s, &used);
            n.outputs.push_back(used == s.size() ? Value(d) : Value(s));
          } catch (...) {
            n.outputs.push_back(Value(s));
          }
        }
      } else {
        const NodeType* t = NodeLibrary::instance().find(n.type);
        if (!t) throw std::runtime_error("unknown node type " + n.type);
        evalMapped(*t, n, inputs, *this);
      }
    } catch (const std::exception& e) {
      n.error = e.what();
      n.outputs.assign(outputsOf(n).size(), Value());
    }
    n.dirty = false;
    if (doc) bake(n, *doc);
  }
  return count;
}

// ---- persistence -------------------------------------------------------------------------------

namespace {
json valueToJson(const Value& v) {
  if (auto* d = std::get_if<double>(&v.v)) return {{"n", *d}};
  if (auto* p = std::get_if<Vec3>(&v.v)) return {{"p", {p->x, p->y, p->z}}};
  if (auto* s = std::get_if<std::string>(&v.v)) return {{"t", *s}};
  if (auto* l = std::get_if<List>(&v.v)) {
    json a = json::array();
    for (auto& x : *l) a.push_back(valueToJson(x));
    return json{{"l", a}};
  }
  return json::object();
}
Value valueFromJson(const json& j) {
  if (j.contains("n")) return Value(j["n"].get<double>());
  if (j.contains("p")) return Value(Vec3{j["p"][0], j["p"][1], j["p"][2]});
  if (j.contains("t")) return Value(j["t"].get<std::string>());
  if (j.contains("l")) {
    List l;
    for (auto& x : j["l"]) l.push_back(valueFromJson(x));
    return Value(std::move(l));
  }
  return {};
}
}  // namespace

std::string Graph::toJson() const {
  json j;
  j["nodes"] = json::array();
  for (auto& [id, n] : nodes_) {
    json jn{{"id", id}, {"type", n.type}, {"label", n.label}, {"x", n.x}, {"y", n.y}, {"bake", n.bake},
            {"code", n.code}, {"scriptOutputs", n.scriptOutputs}, {"baked", n.baked}};
    for (auto& [port, v] : n.params) jn["params"][std::to_string(port)] = valueToJson(v);
    j["nodes"].push_back(jn);
  }
  j["links"] = json::array();
  for (auto& l : links_) j["links"].push_back({l.fromNode, l.fromPort, l.toNode, l.toPort});
  return j.dump();
}

void Graph::fromJson(const std::string& text) {
  nodes_.clear();
  links_.clear();
  if (text.empty()) return;
  json j = json::parse(text);
  for (auto& jn : j.value("nodes", json::array())) {
    Node n;
    n.id = jn["id"];
    n.type = jn["type"];
    n.label = jn.value("label", n.type);
    n.x = jn.value("x", 0.0);
    n.y = jn.value("y", 0.0);
    n.bake = jn.value("bake", true);
    n.code = jn.value("code", "");
    n.scriptOutputs = jn.value("scriptOutputs", std::vector<std::string>{"a"});
    n.baked = jn.value("baked", std::vector<ObjectId>{});
    if (jn.contains("params"))
      for (auto& [k, v] : jn["params"].items()) n.params[std::stoi(k)] = valueFromJson(v);
    nextId_ = std::max(nextId_, n.id + 1);
    nodes_[n.id] = std::move(n);
  }
  for (auto& jl : j.value("links", json::array()))
    links_.push_back({jl[0].get<std::uint64_t>(), jl[1].get<int>(), jl[2].get<std::uint64_t>(), jl[3].get<int>()});
}

}  // namespace ak::graph
