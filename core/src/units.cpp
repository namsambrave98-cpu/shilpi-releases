#include <akriti/blocks.hpp>
#include <akriti/units.hpp>

#include "xform.hpp"

#include <akriti/annotation.hpp>
#include <akriti/bim.hpp>
#include <akriti/drafting.hpp>
#include <akriti/draft/entity.hpp>
#include <akriti/geometry.hpp>
#include <akriti/sheets.hpp>
#include <akriti/lighting.hpp>
#include <akriti/mapping.hpp>

#include <cstdio>
#include <set>
#include <algorithm>
#include <sstream>

namespace ak::units {
namespace {

Vec3 times(const Vec3& v, double f) { return v * f; }

// Saved views, construction planes, positions, guides and the base point are kept as text.
std::string scaledNote(const std::string& key, const std::string& value, double f) {
  auto num = [](double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.17g", v);
    return std::string(b);
  };
  std::istringstream lines(value);
  std::string line, out;
  auto words = [](const std::string& l) {
    std::istringstream s(l);
    std::vector<std::string> w;
    for (std::string x; s >> x;) w.push_back(x);
    return w;
  };
  auto scaleWord = [&](std::string& w) {
    char* end = nullptr;
    const double v = std::strtod(w.c_str(), &end);
    if (end != w.c_str() && !*end) w = num(v * f);
  };
  auto join = [](const std::vector<std::string>& w) {
    std::string s;
    for (auto& x : w) s += (s.empty() ? "" : " ") + x;
    return s;
  };
  if (key == "basepoint") {
    std::string s = value;
    for (char& c : s)
      if (c == ',') c = ' ';
    auto w = words(s);
    for (auto& x : w) scaleWord(x);
    s.clear();
    for (auto& x : w) s += (s.empty() ? "" : ",") + x;
    return s;
  }
  while (std::getline(lines, line)) {
    auto w = words(line);
    if (key.rfind("view:", 0) == 0) {
      // kind yaw pitch distance height fov target-x target-y target-z parallel roll
      for (std::size_t i : {3, 4, 6, 7, 8})
        if (i < w.size()) scaleWord(w[i]);
    } else if (key.rfind("cplane:", 0) == 0 || key.rfind("viewplane:", 0) == 0) {
      for (std::size_t i = 0; i < 3 && i < w.size(); ++i) scaleWord(w[i]);
    } else if (key.rfind("position:", 0) == 0) {
      for (std::size_t i = 2; i < w.size(); ++i) scaleWord(w[i]);
    } else if (key == "guides") {
      for (std::size_t i = 0; i < 3 && i < w.size(); ++i) scaleWord(w[i]);
    }
    out += join(w) + (lines.eof() ? "" : "\n");
  }
  return out;
}

bool keptAsText(const std::string& key) {
  return key == "basepoint" || key == "guides" || key.rfind("view:", 0) == 0 || key.rfind("viewplane:", 0) == 0 || key.rfind("cplane:", 0) == 0 || key.rfind("position:", 0) == 0;
}

Object scaled(const Object& src, double f) {
  Object o = src;
  const xf::Map map = xf::Map::scale(Plane::worldXY(), {}, f, f, f);
  if (o.space != 0) {  // on a page: it stays where it is on paper, but a detail looks at the scaled model
    if (o.detail) {
      o.detail->target = times(o.detail->target, f);
      o.detail->distance *= f;
      o.detail->scale *= f;
    }
    return o;
  }
  o.history.reset();  // the numbers it was made from are in the old unit
  if (o.block) {
    for (int i : {3, 7, 11}) o.block->at[std::size_t(i)] *= f;
  }
  if (o.drafting && o.drafting->fill) {
    auto& fill = *o.drafting->fill;
    if (!fill.region.IsNull()) fill.region = xf::apply(fill.region, map);
    fill.plane.origin = times(fill.plane.origin, f);
    fill.scale *= f;
    if (fill.gradient) fill.gradient->from = times(fill.gradient->from, f), fill.gradient->to = times(fill.gradient->to, f);
    if (fill.source)
      for (auto& p : fill.source->seeds) p = times(p, f);
  }
  if (o.drafting && o.drafting->arrows) o.drafting->arrows->size *= f;
  if (o.light) o.light->reach *= f;
  if (o.clip) o.clip->depth *= f;
  if (o.captive) {
    auto c = std::make_shared<CaptiveLink>(*o.captive);
    for (TopoDS_Shape* s : {&c->shape, &c->rest, &c->made})
      if (!s->IsNull()) *s = xf::apply(*s, map);
    c->falloff *= f;
    o.captive = c;
  }
  if (o.annotation) {
    Annotation& a = *o.annotation;
    for (auto& p : a.points) p = times(p, f);
    if (a.textAt) a.textAt = times(*a.textAt, f);
    a.plane.origin = times(a.plane.origin, f);
  } else if (!o.shape.IsNull()) {
    o.shape = xf::apply(o.shape, map);
    mapping::follow(o);   // parts of blocks are not stored through the document, which does this
  }
  return o;
}

}  // namespace

void scaleModel(Document& doc, double f) {
  if (!(f > 0) || f == 1) return;
  if (doc.state().blockEdit) throw GeometryError("finish editing the block first (BlockEditClose)");
  Transaction tx(doc, "Scale the model");
  // Blocks first: each use is the definition moved, so the definitions carry the size.
  doc.editState("Scale the model", [&](Document::State& s) {
    for (auto& b : s.blocks) {
      auto def = std::make_shared<BlockDef>(*b);
      for (auto& o : def->objects) o = std::make_shared<const Object>(scaled(*o, f));
      b = def;
    }
  });
  const auto levels = bim::levels(doc);
  for (auto id : doc.objectIds())
    if (auto o = doc.get(id)) {
      Object n = scaled(*o, f);
      if (n.block && n.block == o->block && !n.shape.IsPartner(o->shape)) {
        // A use at the origin is the same use of a smaller or larger block. replace() does not take a new
        // shape for one, so it is put back as blocks::rebuild does.
        doc.editState("Scale the model", [&](Document::State& s) { s.objects.erase(id); });
        doc.add(std::move(n));
      } else {
        doc.replace(id, std::move(n));
      }
    }
  for (auto& l : levels)
    if (l.elevation != 0) bim::setLevel(doc, l.name, l.elevation * f);
  sheets::scaleModel(doc, f);
  if (auto g = lighting::ground(doc); g.height != 0) g.height *= f, lighting::setGround(doc, g);
  std::vector<std::pair<std::string, std::string>> notes;
  for (auto& [k, v] : doc.state().notes)
    if (keptAsText(k)) notes.push_back({k, scaledNote(k, v, f)});
  for (auto& [k, v] : notes) doc.setNote(k, v);
}

void change(Document& doc, LengthUnit to, bool keepSize) {
  const LengthUnit from = doc.state().units;
  if (from == to) return;
  const double f = unitToMm(from) / unitToMm(to);
  Transaction tx(doc, "Units");
  if (keepSize) scaleModel(doc, f);
  doc.editState("Units", [&](Document::State& s) {
    s.units = to;
    // These are real sizes, not geometry: they stay the size they were.
    s.absoluteTolerance *= f;
    s.linetypeScale *= f;
    s.hatchScale *= f;
  });
  // Text and dimensions are sized in mm on paper, and write their lengths by the unit.
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o || !o->annotation) continue;
    Object c = *o;
    if (c.space != 0) c.annotation->styled["OnPage"] = "Yes";
    annotation::resolve(doc, *c.annotation);
    c.shape = drafting::build(*c.annotation);
    doc.replace(id, c);
  }
  // Steel's numbers are millimetres whatever the file's unit is. Without a shape it is drawn anew from them,
  // at its real size, when the step ends (steel/follow.cpp).
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o || !o->steel) continue;
    Object c = *o;
    c.shape = {};
    doc.replace(id, c);
  }
  // And the uses of blocks that hold steel, which are drawn from the same numbers.
  std::set<int> withSteel;
  for (const auto& b : doc.state().blocks)
    if (std::any_of(b->objects.begin(), b->objects.end(), [](const ObjectPtr& m) { return m->steel != nullptr; })) withSteel.insert(b->id);
  if (!withSteel.empty()) blocks::rebuild(doc, withSteel);
  annotation::refresh(doc);
}

void scaleNew(Document& doc, const std::vector<ObjectId>& before, const std::vector<int>& blocksBefore, double f) {
  if (f == 1) return;
  const std::set<ObjectId> old(before.begin(), before.end());
  const std::set<int> oldBlocks(blocksBefore.begin(), blocksBefore.end());
  Transaction tx(doc, "Import");
  doc.editState("Import", [&](Document::State& s) {
    for (auto& b : s.blocks) {
      if (oldBlocks.count(b->id)) continue;
      auto def = std::make_shared<BlockDef>(*b);
      for (auto& o : def->objects) o = std::make_shared<const Object>(scaled(*o, f));
      b = def;
    }
  });
  for (auto id : doc.objectIds())
    if (!old.count(id))
      if (auto o = doc.get(id)) {
        Object c = scaled(*o, f);
        if (c.annotation) {
          if (c.space != 0) c.annotation->styled["OnPage"] = "Yes";
          annotation::resolve(doc, *c.annotation);
          c.shape = drafting::build(*c.annotation);
        }
        doc.replace(id, c);
      }
}

void copyInMm(const Document& from, Document& to) {
  to.editState("Copy", [&](Document::State& s) { s = from.state(); });
  if (from.state().units == LengthUnit::Millimetre) return;
  // Dimensions go on reading in the unit they were drawn in.
  const char* was = from.state().units == LengthUnit::Centimetre ? "Centimetres"
                    : from.state().units == LengthUnit::Metre    ? "Metres"
                    : from.state().units == LengthUnit::Inch     ? "Inches"
                                                                 : "Feet";
  for (auto id : to.objectIds()) {
    auto o = to.get(id);
    if (!o || !o->annotation) continue;
    Object c = *o;
    for (const char* key : {"LengthUnits", "AreaUnits"})
      if (annotation::value(*c.annotation, key) == "ModelUnits") c.annotation->overrides[key] = was;
    to.replace(id, c);
  }
  change(to, LengthUnit::Millimetre, true);
}

const char* drawingName(LengthUnit u) {
  switch (u) {
    case LengthUnit::Centimetre: return "Centimeters";
    case LengthUnit::Metre: return "Meters";
    case LengthUnit::Inch: return "Inches";
    case LengthUnit::Foot: return "Feet";
    default: return "Millimeters";
  }
}
LengthUnit drawingUnit(const std::string& name) {
  for (LengthUnit u : {LengthUnit::Centimetre, LengthUnit::Metre, LengthUnit::Inch, LengthUnit::Foot})
    if (name == drawingName(u)) return u;
  return LengthUnit::Millimetre;
}

void changeDrawing(draft::MemDb& db, LengthUnit to, double f) {
  using draft::EType;
  draft::Tables t = db.tables();
  db.begin("Units");
  if (f != 1) {
    const draft::Xform by = draft::Xform::scale({}, f, f);
    auto grow = [&](draft::Entity& e) {
      const double sx = e.sx, sy = e.sy;
      draft::transform(e, by);
      if (e.type == EType::Insert) e.sx = sx, e.sy = sy;  // the block itself is scaled
      e.lift *= f;
    };
    const std::vector<draft::Id> model = db.orderOf("");
    for (draft::Id id : model)
      if (const draft::Entity* e = db.get(id)) {
        draft::Entity c = *e;
        grow(c);
        db.set(id, std::move(c));
      }
    // On a sheet only the windows onto the model change: they show the same thing as before.
    for (auto& layout : t.layouts) {
      const std::vector<draft::Id> sheet = db.orderOf(layout.name);
      for (draft::Id id : sheet)
        if (const draft::Entity* e = db.get(id); e && e->type == EType::Viewport && e->v.size() > 1) {
          draft::Entity c = *e;
          c.v[1].p = c.v[1].p * f;
          c.patternScale /= f;
          db.set(id, std::move(c));
        }
    }
    for (auto& [name, def] : t.blocks) {
      auto b = std::make_shared<draft::BlockDef>(*def);
      b->base = b->base * f;
      for (auto& e : b->entities) grow(e);
      def = b;
    }
    for (auto& d : t.dimStyles) d.scale *= f;
    for (auto& s : t.textStyles) s.height *= f;
    t.textHeight *= f;
    t.ltscale *= f;
    t.limLo = t.limLo * f, t.limHi = t.limHi * f;
  }
  t.insunits = drawingName(to);
  db.setTables(std::move(t));
  db.commit();
}

}  // namespace ak::units
