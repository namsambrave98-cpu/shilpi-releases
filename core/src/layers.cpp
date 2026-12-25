#include <akriti/layers.hpp>
#include "xform.hpp"
#include <akriti/naming.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>

namespace ak::layers {

namespace {

bool isUnder(const Document& doc, LayerId id, LayerId ancestor) {
  int guard = 0;
  for (auto* l = doc.layer(id); l && guard++ < 64; l = l->parent == kNoLayer ? nullptr : doc.layer(l->parent))
    if (l->id == ancestor) return true;
  return false;
}

Layer* find(Document::State& s, LayerId id) {
  for (auto& l : s.layers)
    if (l.id == id) return &l;
  return nullptr;
}

void nameMustBeFree(const Document& doc, LayerId parent, const std::string& name, const std::set<LayerId>& except) {
  for (auto& l : doc.state().layers)
    if (l.parent == parent && l.name == name && !except.count(l.id))
      throw std::runtime_error("there is already a layer called " + name + " there");
}

// Only the topmost of the given layers: the rest move with them.
std::vector<LayerId> topmost(const Document& doc, const std::vector<LayerId>& ids) {
  std::vector<LayerId> out;
  for (auto& r : tree(doc, true)) {
    if (std::find(ids.begin(), ids.end(), r.id) == ids.end()) continue;
    bool below = false;
    for (auto o : ids)
      if (o != r.id && isUnder(doc, r.id, o)) below = true;
    if (!below) out.push_back(r.id);
  }
  return out;
}

// Put `ids` right before `before` among the siblings under `parent` (or at the end).
void place(Document::State& s, const std::vector<LayerId>& ids, LayerId parent, std::optional<LayerId> before) {
  std::vector<Layer> taken;
  for (auto id : ids)
    for (auto it = s.layers.begin(); it != s.layers.end(); ++it)
      if (it->id == id) {
        taken.push_back(*it);
        s.layers.erase(it);
        break;
      }
  for (auto& l : taken) l.parent = parent;
  auto at = s.layers.end();
  if (before)
    at = std::find_if(s.layers.begin(), s.layers.end(), [&](const Layer& l) { return l.id == *before; });
  s.layers.insert(at, taken.begin(), taken.end());
}

std::vector<LayerId> siblings(const Document& doc, LayerId parent) {
  std::vector<LayerId> out;
  for (auto& l : doc.state().layers)
    if (l.parent == parent) out.push_back(l.id);
  return out;
}

}  // namespace

std::vector<Row> tree(const Document& doc, bool all) {
  std::vector<Row> out;
  std::map<LayerId, std::vector<const Layer*>> kids;
  for (auto& l : doc.state().layers) {
    // A layer whose parent is gone shows at the top rather than vanishing.
    LayerId p = l.parent != kNoLayer && doc.layer(l.parent) && l.parent != l.id ? l.parent : kNoLayer;
    kids[p].push_back(&l);
  }
  std::function<void(LayerId, int)> walk = [&](LayerId p, int depth) {
    if (depth > 64) return;
    auto it = kids.find(p);
    if (it == kids.end()) return;
    for (auto* l : it->second) {
      bool has = kids.count(l->id) > 0;
      out.push_back({l->id, depth, has});
      if (has && (all || l->expanded)) walk(l->id, depth + 1);
    }
  };
  walk(kNoLayer, 0);
  return out;
}

std::string freeName(const Document& doc, LayerId parent, const std::string& base) {
  std::set<std::string> used;
  for (auto& l : doc.state().layers)
    if (l.parent == parent) used.insert(l.name);
  if (!base.empty() && !used.count(base)) return base;
  char b[32];
  for (int i = 1;; ++i) {
    std::snprintf(b, sizeof b, " %02d", i);
    std::string n = (base.empty() ? "Layer" : base) + b;
    if (!used.count(n)) return n;
  }
}

Color randomColor(unsigned seed) {
  // Golden-angle steps round the colour wheel keep neighbours apart; dark enough to read on the grey views.
  double h = std::fmod(seed * 137.508, 360.0) / 60.0, s = 0.75, v = (seed / 7) % 2 ? 0.62 : 0.82;
  int i = int(h) % 6;
  double f = h - std::floor(h), p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  double r[6] = {v, q, p, p, t, v}, g[6] = {t, v, v, q, p, p}, b[6] = {p, p, t, v, v, q};
  return Color{std::uint8_t(r[i] * 255), std::uint8_t(g[i] * 255), std::uint8_t(b[i] * 255), 255};
}

LayerId create(Document& doc, LayerId parent, const std::string& name, std::optional<Color> color,
               std::optional<LayerId> after) {
  std::string n = name.empty() ? freeName(doc, parent) : name;
  if (n.find("::") != std::string::npos) throw std::runtime_error("a layer name cannot hold \"::\"");
  nameMustBeFree(doc, parent, n, {});
  LayerId id = 0;
  doc.editState("New layer", [&](Document::State& s) {
    for (auto& l : s.layers) id = std::max(id, l.id + 1);
    Layer l;
    l.id = id, l.name = n, l.parent = parent, l.color = color.value_or(Color{0, 0, 0});
    if (auto* p = parent == kNoLayer ? nullptr : find(s, parent)) p->expanded = true;
    auto at = s.layers.end();
    if (after) {
      at = std::find_if(s.layers.begin(), s.layers.end(), [&](const Layer& x) { return x.id == *after; });
      if (at != s.layers.end()) ++at;
    }
    s.layers.insert(at, l);
  });
  return id;
}

void rename(Document& doc, LayerId id, const std::string& name) {
  auto* l = doc.layer(id);
  if (!l || l->name == name) return;
  if (name.empty()) throw std::runtime_error("a layer needs a name");
  if (name.find("::") != std::string::npos) throw std::runtime_error("a layer name cannot hold \"::\"");
  nameMustBeFree(doc, l->parent, name, {id});
  doc.editState("Rename layer", [&](Document::State& s) { find(s, id)->name = name; });
}

void edit(Document& doc, const std::string& label, const std::vector<LayerId>& ids, const std::function<void(Layer&)>& f) {
  doc.editState(label, [&](Document::State& s) {
    for (auto id : ids)
      if (auto* l = find(s, id)) f(*l);
  });
}

void move(Document& doc, const std::vector<LayerId>& ids, LayerId parent, std::optional<LayerId> before) {
  auto top = topmost(doc, ids);
  std::set<LayerId> moving(top.begin(), top.end());
  std::set<std::string> names;
  for (auto id : top) {
    if (parent != kNoLayer && isUnder(doc, parent, id)) throw std::runtime_error("a layer cannot go inside itself");
    auto* l = doc.layer(id);
    nameMustBeFree(doc, parent, l->name, moving);
    if (!names.insert(l->name).second) throw std::runtime_error("two layers called " + l->name + " cannot share a place");
  }
  if (before && moving.count(*before)) {
    // Dropped on itself: aim for the next sibling that stays.
    auto sib = siblings(doc, parent);
    auto it = std::find(sib.begin(), sib.end(), *before);
    while (it != sib.end() && moving.count(*it)) ++it;
    before = it == sib.end() ? std::optional<LayerId>{} : *it;
  }
  doc.editState("Move layer", [&](Document::State& s) {
    place(s, top, parent, before);
    if (auto* p = parent == kNoLayer ? nullptr : find(s, parent)) p->expanded = true;
  });
}

void moveUp(Document& doc, const std::vector<LayerId>& ids) {
  auto top = topmost(doc, ids);
  if (top.empty()) return;
  Transaction tx(doc, "Move layer up");
  for (auto id : top) {
    LayerId parent = doc.layer(id)->parent;
    auto sib = siblings(doc, parent);
    auto it = std::find(sib.begin(), sib.end(), id);
    if (it == sib.begin() || std::find(top.begin(), top.end(), *(it - 1)) != top.end()) continue;
    LayerId before = *(it - 1);
    doc.editState("Move layer up", [&](Document::State& s) { place(s, {id}, parent, before); });
  }
}

void moveDown(Document& doc, const std::vector<LayerId>& ids) {
  auto top = topmost(doc, ids);
  if (top.empty()) return;
  Transaction tx(doc, "Move layer down");
  for (auto r = top.rbegin(); r != top.rend(); ++r) {
    LayerId parent = doc.layer(*r)->parent;
    auto sib = siblings(doc, parent);
    auto it = std::find(sib.begin(), sib.end(), *r);
    if (it + 1 == sib.end() || std::find(top.begin(), top.end(), *(it + 1)) != top.end()) continue;
    std::optional<LayerId> before;
    if (it + 2 != sib.end()) before = *(it + 2);
    doc.editState("Move layer down", [&](Document::State& s) { place(s, {*r}, parent, before); });
  }
}

void moveUpOneParent(Document& doc, const std::vector<LayerId>& ids) {
  Transaction tx(doc, "Move layer up one parent");
  for (auto id : topmost(doc, ids)) {
    LayerId parent = doc.layer(id)->parent;
    if (parent == kNoLayer) continue;
    LayerId grand = doc.layer(parent)->parent;
    nameMustBeFree(doc, grand, doc.layer(id)->name, {id});
    // It lands right after its old parent.
    auto sib = siblings(doc, grand);
    auto it = std::find(sib.begin(), sib.end(), parent);
    std::optional<LayerId> before;
    if (it != sib.end() && it + 1 != sib.end()) before = *(it + 1);
    doc.editState("Move layer", [&](Document::State& s) { place(s, {id}, grand, before); });
  }
}

std::vector<ObjectId> objectsOn(const Document& doc, const std::vector<LayerId>& ids, bool sub) {
  std::set<LayerId> want(ids.begin(), ids.end());
  if (sub)
    for (auto id : ids)
      for (auto c : doc.sublayers(id, true)) want.insert(c);
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (want.count(o->layer)) out.push_back(id);
  return out;
}

void remove(Document& doc, const std::vector<LayerId>& ids) {
  std::set<LayerId> gone(ids.begin(), ids.end());
  for (auto id : ids)
    for (auto c : doc.sublayers(id, true)) gone.insert(c);
  if (gone.count(doc.state().currentLayer)) throw std::runtime_error("the current layer cannot be deleted; make another one current first");
  if (gone.size() >= doc.state().layers.size()) throw std::runtime_error("a document needs at least one layer");
  Transaction tx(doc, "Delete layer");
  for (auto id : objectsOn(doc, ids, true)) doc.remove(id);
  // Members of blocks move to the current layer: other uses of the block still show them.
  doc.editState("Delete layer", [&](Document::State& s) {
    for (auto& b : s.blocks)
      if (std::any_of(b->objects.begin(), b->objects.end(), [&](auto& m) { return gone.count(m->layer) > 0; })) {
        auto d = std::make_shared<BlockDef>(*b);
        for (auto& m : d->objects)
          if (gone.count(m->layer)) {
            auto n = std::make_shared<Object>(*m);
            n->layer = s.currentLayer;
            m = n;
          }
        b = d;
      }
  });
  std::vector<std::pair<ObjectId, Object>> details;
  for (auto& [id, o] : doc.state().objects)
    if (o->clip) {
      Object d = *o;
      if (std::erase_if(d.clip->layers, [&](LayerId l) { return gone.count(l) > 0; })) details.push_back({id, d});
    } else if (o->detail) {
      Object d = *o;
      if (std::erase_if(d.detail->layers, [&](auto& kv) { return gone.count(kv.first) > 0; })) details.push_back({id, d});
    }
  for (auto& [id, d] : details) doc.replace(id, d);
  doc.editState("Delete layer", [&](Document::State& s) {
    std::erase_if(s.layers, [&](const Layer& l) { return gone.count(l.id) > 0; });
    for (auto& lay : s.layouts) std::erase_if(lay.layers, [&](auto& kv) { return gone.count(kv.first) > 0; });
  });
}

std::vector<LayerId> duplicate(Document& doc, const std::vector<LayerId>& ids, bool withObjects) {
  std::vector<LayerId> made;
  Transaction tx(doc, withObjects ? "Duplicate layer and objects" : "Duplicate layer");
  xf::Regroup regroup(doc);   // the copies are grouped among themselves
  std::function<LayerId(LayerId, LayerId, bool)> copy = [&](LayerId src, LayerId parent, bool top) {
    Layer l = *doc.layer(src);
    std::string name = top ? freeName(doc, parent, l.name + " - Copy") : l.name;
    LayerId id = create(doc, parent, name, l.color, top ? std::optional<LayerId>(src) : std::nullopt);
    l.id = id, l.name = name, l.parent = parent;
    doc.setLayer(l);
    if (withObjects)
      for (auto oid : objectsOn(doc, {src}, false)) {
        Object o = *doc.get(oid);
        o.id = kNoObject;
        o.layer = id;
        o.names = nameFresh(o.shape, nextTag("duplayer"));
        regroup(doc.add(o));
      }
    for (auto c : doc.sublayers(src)) copy(c, id, false);
    return id;
  };
  for (auto id : topmost(doc, ids)) made.push_back(copy(id, doc.layer(id)->parent, true));
  return made;
}

int purgeEmpty(Document& doc) {
  std::vector<LayerId> gone;
  for (auto& l : doc.state().layers) {
    auto below = doc.sublayers(l.id, true);
    if (l.id == doc.state().currentLayer || std::find(below.begin(), below.end(), doc.state().currentLayer) != below.end())
      continue;
    if (objectsOn(doc, {l.id}, true).empty()) gone.push_back(l.id);
  }
  if (!gone.empty()) remove(doc, gone);
  return int(gone.size());
}

void setVisible(Document& doc, const std::vector<LayerId>& ids, bool on) {
  LayerId cur = doc.state().currentLayer;
  std::vector<LayerId> todo;
  for (auto id : ids)
    if (on || !isUnder(doc, cur, id)) todo.push_back(id);
  if (todo.empty() && !ids.empty()) throw std::runtime_error("the current layer cannot be turned off");
  edit(doc, on ? "Layer on" : "Layer off", todo, [&](Layer& l) { l.visible = on; });
}

void setLocked(Document& doc, const std::vector<LayerId>& ids, bool locked) {
  LayerId cur = doc.state().currentLayer;
  std::vector<LayerId> todo;
  for (auto id : ids)
    if (!locked || !isUnder(doc, cur, id)) todo.push_back(id);
  if (todo.empty() && !ids.empty()) throw std::runtime_error("the current layer cannot be locked");
  edit(doc, locked ? "Lock layer" : "Unlock layer", todo, [&](Layer& l) { l.locked = locked; });
}

void oneLayerOn(Document& doc, LayerId id) {
  if (!doc.layer(id)) return;
  doc.editState("One layer on", [&](Document::State& s) {
    std::set<LayerId> keep;
    int guard = 0;
    for (auto* l = find(s, id); l && guard++ < 64; l = l->parent == kNoLayer ? nullptr : find(s, l->parent)) keep.insert(l->id);
    for (auto& l : s.layers) l.visible = keep.count(l.id) > 0;
    find(s, id)->locked = false;
    s.currentLayer = id;
  });
}

void allOn(Document& doc) {
  doc.editState("All layers on", [](Document::State& s) {
    for (auto& l : s.layers) l.visible = true;
  });
}

void changeObjectLayer(Document& doc, const std::vector<ObjectId>& objects, LayerId layer) {
  if (!doc.layer(layer)) return;
  Transaction tx(doc, "Change object layer");
  for (auto id : objects)
    if (auto src = doc.get(id); src && src->layer != layer) {
      Object o = *src;
      o.layer = layer;
      doc.replace(id, o);
    }
}

std::vector<ObjectId> copyObjectsToLayer(Document& doc, const std::vector<ObjectId>& objects, LayerId layer) {
  std::vector<ObjectId> out;
  if (!doc.layer(layer)) return out;
  Transaction tx(doc, "Copy objects to layer");
  for (auto id : objects)
    if (auto src = doc.get(id)) {
      Object o = *src;
      o.id = kNoObject;
      o.layer = layer;
      o.names = nameFresh(o.shape, nextTag("copylayer"));
      out.push_back(doc.add(o));
    }
  return out;
}

const LayerOverride* overrideOf(const Document& doc, const ViewContext& view, LayerId id) {
  const LayerOverrides* m = nullptr;
  if (view.detail) {
    // The document keeps objects alive while nothing changes, so the pointer stays good until the next edit.
    auto it = doc.state().objects.find(view.detail);
    if (it != doc.state().objects.end() && it->second->detail) m = &it->second->detail->layers;
  } else if (view.layout) {
    if (auto* l = doc.layout(view.layout)) m = &l->layers;
  }
  if (!m) return nullptr;
  auto it = m->find(id);
  return it == m->end() ? nullptr : &it->second;
}

void editOverride(Document& doc, const ViewContext& view, const std::vector<LayerId>& ids,
                  const std::function<void(LayerOverride&)>& f) {
  auto apply = [&](LayerOverrides& m) {
    for (auto id : ids) {
      auto* l = doc.layer(id);
      if (!l) continue;
      LayerOverride o = m.count(id) ? m[id] : LayerOverride{};
      f(o);
      if (o.visible && *o.visible) o.visible.reset();
      if (o.empty()) m.erase(id);
      else m[id] = o;
    }
  };
  if (view.detail) {
    auto src = doc.get(view.detail);
    if (!src || !src->detail) return;
    Transaction tx(doc, "Layer in detail");
    Object o = *src;
    apply(o.detail->layers);
    doc.replace(view.detail, o);
  } else if (view.layout) {
    doc.editState("Layer in layout", [&](Document::State& s) {
      for (auto& l : s.layouts)
        if (l.id == view.layout) apply(l.layers);
    });
  }
}

void matchProperties(Document& doc, const std::vector<LayerId>& ids, LayerId from) {
  auto* src = doc.layer(from);
  if (!src) return;
  Layer m = *src;
  LayerId cur = doc.state().currentLayer;
  edit(doc, "Match layer", ids, [&](Layer& l) {
    Layer n = m;
    n.id = l.id, n.name = l.name, n.parent = l.parent, n.expanded = l.expanded;
    if (l.id == cur) n.visible = l.visible, n.locked = l.locked;
    l = n;
  });
}

// ---- states ------------------------------------------------------------------------------

void saveState(Document& doc, const std::string& name, const ViewContext& view) {
  if (name.empty()) throw std::runtime_error("a layer state needs a name");
  LayerState st;
  st.name = name;
  st.layers = doc.state().layers;
  st.current = doc.state().currentLayer;
  if (view.layout)
    for (auto& l : st.layers)
      if (auto* o = overrideOf(doc, view, l.id)) st.look[l.id] = *o;
  doc.editState("Save layer state", [&](Document::State& s) {
    for (auto& x : s.layerStates)
      if (x.name == name) {
        x = st;
        return;
      }
    s.layerStates.push_back(st);
  });
}

namespace {
std::string pathIn(const std::vector<Layer>& all, LayerId id) {
  std::string path;
  for (int guard = 0; id != kNoLayer && guard < 64; ++guard) {
    auto it = std::find_if(all.begin(), all.end(), [&](const Layer& l) { return l.id == id; });
    if (it == all.end()) break;
    path = path.empty() ? it->name : it->name + "::" + path;
    id = it->parent;
  }
  return path;
}
}  // namespace

int restoreState(Document& doc, const std::string& name, const Restore& w, const ViewContext& view) {
  const LayerState* found = nullptr;
  for (auto& x : doc.state().layerStates)
    if (x.name == name) found = &x;
  if (!found) throw std::runtime_error("there is no layer state called " + name);
  const LayerState st = *found;
  std::map<std::string, const Layer*> byPath;
  std::map<std::string, LayerOverride> lookByPath;
  for (auto& l : st.layers) {
    std::string p = pathIn(st.layers, l.id);
    byPath[p] = &l;
    if (st.look.count(l.id)) lookByPath[p] = st.look.at(l.id);
  }
  int n = 0;
  Transaction tx(doc, "Restore layer state");
  if (view.layout) {
    std::vector<LayerId> all;
    for (auto& l : doc.state().layers) all.push_back(l.id);
    for (auto id : all) {
      auto it = byPath.find(doc.layerPath(id));
      if (it == byPath.end()) continue;
      const Layer& from = *it->second;
      const Layer& now = *doc.layer(id);
      LayerOverride look = lookByPath.count(it->first) ? lookByPath[it->first] : LayerOverride{};
      ++n;
      editOverride(doc, view, {id}, [&](LayerOverride& o) {
        if (w.visible) o.visible = from.visible && look.visible.value_or(true);
        auto set = [](auto& slot, auto value, auto base) {
          if (value == base) slot.reset();
          else slot = value;
        };
        if (w.color) set(o.color, look.color.value_or(from.color), now.color);
        if (w.printColor) set(o.printColor, look.printColor.value_or(from.printColor), now.printColor);
        if (w.printWidth) set(o.printWidth, look.printWidth.value_or(from.printWidth), now.printWidth);
      });
    }
    return n;
  }
  std::string currentPath = pathIn(st.layers, st.current);
  std::map<LayerId, std::string> paths;
  for (auto& l : doc.state().layers) paths[l.id] = doc.layerPath(l.id);
  doc.editState("Restore layer state", [&](Document::State& s) {
    for (auto& l : s.layers) {
      auto it = byPath.find(paths[l.id]);
      if (it == byPath.end()) continue;
      const Layer& f = *it->second;
      ++n;
      if (w.visible) l.visible = f.visible, l.modelOn = f.modelOn;
      if (w.locked) l.locked = f.locked;
      if (w.color) l.color = f.color;
      if (w.material) l.material = f.material;
      if (w.expanded) l.expanded = f.expanded;
      if (w.linetype) l.linetype = f.linetype;
      if (w.printColor) l.printColor = f.printColor;
      if (w.printWidth) l.printWidth = f.printWidth;
      if (w.section) l.section = f.section;
      if (w.newDetailOn) l.newDetailOn = f.newDetailOn;
      if (w.current && paths[l.id] == currentPath) s.currentLayer = l.id;
    }
    // The current layer is always on.
    int guard = 0;
    for (auto* l = find(s, s.currentLayer); l && guard++ < 64; l = l->parent == kNoLayer ? nullptr : find(s, l->parent))
      l->visible = true;
  });
  return n;
}

void renameState(Document& doc, const std::string& from, const std::string& to) {
  if (to.empty() || from == to) return;
  for (auto& x : doc.state().layerStates)
    if (x.name == to) throw std::runtime_error("there is already a layer state called " + to);
  doc.editState("Rename layer state", [&](Document::State& s) {
    for (auto& x : s.layerStates)
      if (x.name == from) x.name = to;
  });
}

void deleteState(Document& doc, const std::string& name) {
  doc.editState("Delete layer state",
                [&](Document::State& s) { std::erase_if(s.layerStates, [&](const LayerState& x) { return x.name == name; }); });
}

// ---- names -------------------------------------------------------------------------------

bool matches(const std::string& name, const std::string& pattern) {
  auto low = [](std::string s) {
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
  };
  std::string n = low(name), p = low(pattern);
  if (p.empty()) return true;
  if (p.find_first_of("*?") == std::string::npos) return n.find(p) != std::string::npos;
  std::size_t i = 0, j = 0, star = std::string::npos, mark = 0;
  while (i < n.size()) {
    if (j < p.size() && (p[j] == '?' || p[j] == n[i])) ++i, ++j;
    else if (j < p.size() && p[j] == '*') star = j++, mark = i;
    else if (star != std::string::npos) j = star + 1, i = ++mark;
    else return false;
  }
  while (j < p.size() && p[j] == '*') ++j;
  return j == p.size();
}

bool naturalLess(const std::string& a, const std::string& b) {
  std::size_t i = 0, j = 0;
  auto digit = [](char c) { return std::isdigit((unsigned char)c) != 0; };
  while (i < a.size() && j < b.size()) {
    if (digit(a[i]) && digit(b[j])) {
      std::size_t i0 = i, j0 = j;
      while (i < a.size() && a[i] == '0') ++i;
      while (j < b.size() && b[j] == '0') ++j;
      std::size_t i1 = i, j1 = j;
      while (i < a.size() && digit(a[i])) ++i;
      while (j < b.size() && digit(b[j])) ++j;
      if (i - i1 != j - j1) return i - i1 < j - j1;
      int c = a.compare(i1, i - i1, b, j1, j - j1);
      if (c) return c < 0;
      if (i - i0 != j - j0) return i - i0 < j - j0;
    } else {
      int x = std::tolower((unsigned char)a[i]), y = std::tolower((unsigned char)b[j]);
      if (x != y) return x < y;
      ++i, ++j;
    }
  }
  return a.size() - i < b.size() - j;
}

}  // namespace ak::layers
