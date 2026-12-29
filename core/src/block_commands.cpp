// Commands for blocks: make, insert, edit in place, take apart, swap, select and tidy.
#include "xform.hpp"

#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/drafting.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/materials.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;
using xf::keyed;

namespace {

bool isBlock(const Object& o) { return o.block.has_value(); }
bool canJoin(const Object& o) { return notEmpty(o) && !o.detail && !o.clip; }
std::string many(std::size_t n, const std::string& one, const std::string& more = "") {
  return std::to_string(n) + " " + (n == 1 ? one : more.empty() ? one + "s" : more);
}

std::string lastInserted;

BlockPtr blockNamed(const Document& d, const std::string& name) {
  auto b = blocks::find(d, name);
  if (!b) throw GeometryError("there is no block called " + name);
  return b;
}
InputSpec blockChoice(const Document& d, const std::string& prompt, const std::string& key, bool files = false) {
  std::vector<std::string> names;
  for (auto& b : blocks::sorted(d)) names.push_back(b->name);
  InputSpec s = text(prompt, blocks::find(d, lastInserted) ? lastInserted : names.empty() ? "" : names.front());
  if (!files) {
    s.kind = InputKind::Choice;
    s.choices = names;
  }
  return keyed(s, key);
}
void needBlocks(const Document& d) {
  if (d.state().blocks.empty()) throw GeometryError("there are no blocks yet; Block makes one from picked objects");
}

bool fileName(const std::string& s) {
  const auto dot = s.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string e = s.substr(dot + 1);
  for (auto& c : e) c = char(std::tolower((unsigned char)c));
  const auto all = io::importExtensions();
  return std::find(all.begin(), all.end(), e) != all.end();
}

// Every use taken apart down to plain objects.
std::vector<ObjectId> apart(CommandContext& c, ObjectId id, bool deep) {
  auto src = c.doc().get(id);
  std::vector<ObjectId> out;
  for (auto o : blocks::members(c.doc(), *src, deep)) {
    o.id = kNoObject, o.space = src->space, o.revision = 1, o.groups = src->groups;
    if (o.material == kMaterialByParent) o.material = src->material != kMaterialByParent && materialOf(c.doc(), *src) ? materialOf(c.doc(), *src)->id : "";
    out.push_back(c.doc().add(std::move(o)));
  }
  c.doc().remove(id);
  return out;
}

void setUse(Document& d, ObjectId id, int block, const blocks::Matrix& at) {
  auto o = d.get(id);
  if (o->block == BlockRef{block, at}) return;
  Object n = *o;
  n.block = BlockRef{block, at};
  n.shape = blocks::use(d, block, at).shape;
  d.replace(id, n);
}

void put(CommandRegistry& r, const std::string& name, std::vector<std::string> aliases, const std::string& help,
         std::vector<InputSpec> inputs, CommandFn run) {
  add(r, {name, std::move(aliases), help, "Blocks", Persona::All, std::move(inputs), std::move(run)});
}

}  // namespace

void registerBlockCommands(CommandRegistry& r) {
  {
    CommandDef d;
    d.name = "ConvertTextToBlockAttribute", d.group = "Blocks";
    d.help = "Turn a text into one that each use of a block fills in for itself, like the number on a door";
    d.inputs = {objs("Texts to turn into block attributes", [](const Object& o) { return o.annotation && o.annotation->kind == "Text"; }), text("Name of the attribute (key)", "Name"), text("What to ask for", "-")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) return keyed(objs("Texts to turn into block attributes", [](const Object& o) { return o.annotation && o.annotation->kind == "Text"; }), "obj");
      std::string now = "Name";
      if (auto ids = a.objects("obj"); !ids.empty())
        if (auto o = a.doc.get(refObject(ids.front())); o && !annotation::hasFields(o->annotation->text)) {
          now = o->annotation->text.substr(0, o->annotation->text.find('\n'));
          std::erase_if(now, [](char q) { return q == '"' || q == '(' || q == ')' || q == '%' || q == ','; });
        }
      if (!a.has("key")) return keyed(text("Name of the attribute (key)", now.empty() ? "Name" : now), "key");
      if (!a.has("prompt")) return keyed(text("What to ask for", a.text("key")), "prompt");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      auto plain = [](std::string s) {
        std::erase_if(s, [](char q) { return q == '"' || q == '\n' || q == '\r'; });
        return s;
      };
      const std::string key = plain(a.text("key"));
      if (key.empty()) throw GeometryError("an attribute needs a name");
      int n = 0;
      for (auto ref : a.objects("obj")) {
        const ObjectId id = refObject(ref);
        Object o = *c.doc().get(id);
        Annotation& t = *o.annotation;
        if (!annotation::attributes(t.text).empty()) continue;
        // Several texts at once are numbered, so that each can say something else.
        const std::string k = n ? key + " " + std::to_string(n + 1) : key;
        t.text = "%<BlockAttributeText(\"" + k + "\",\"" + plain(a.text("prompt")) + "\",\"" + (annotation::hasFields(t.text) ? "" : plain(t.text)) + "\")>%";
        annotation::resolve(c.doc(), t);
        o.shape = drafting::build(t);
        c.doc().replace(id, o);
        ++n;
      }
      c.resultMessage = n ? many(std::size_t(n), "text") + " turned into block attributes. Block puts them in a block; each use then has its own words under User text" : "Those texts are block attributes already";
    };
    add(r, d);
  }
  put(r, "AddMissingBlockAttributeKeys", {}, "Give every use of a block the attributes that its texts ask for and it doesn't have yet", {}, [](CommandContext& c) {
    std::size_t keys = 0, n = 0;
    const auto& picked = c.doc().selection();
    const bool some = std::any_of(picked.begin(), picked.end(), [&](ObjectId id) { auto o = c.doc().get(id); return o && isBlock(*o); });
    for (auto id : c.doc().objectIds()) {
      auto o = c.doc().get(id);
      if (!o->block || (some && !picked.count(id))) continue;
      Object m = *o;
      std::size_t before = keys;
      for (auto& k : blocks::attributes(c.doc(), o->block->block)) keys += m.userText.emplace(k.key, k.standard).second;
      if (keys != before) c.doc().replace(id, m), ++n;
    }
    c.resultMessage = keys ? many(keys, "attribute") + " added to " + many(n, "use") + " of blocks" : "No use of a block lacks an attribute";
  });
  {
    CommandDef d;
    d.name = "Block", d.aliases = {"B", "BlockDefinition"}, d.group = "Blocks";
    d.help = "Make a block from objects: kept once, used in many places";
    d.inputs = {objs("Objects for the block", canJoin), pt("Base point"), text("Name of the block", "Block 01")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("obj")) return keyed(objs("Objects for the block", canJoin), "obj");
      if (!a.has("base")) return keyed(pt("Base point (Enter: the origin of the construction plane)", "0,0,0"), "base");
      if (!a.has("name"))
        return keyed(text("Name of the block", blocks::freeName(a.doc)), "name", {Opt::text("Description", "", false), Opt::text("Url", "", false), Opt::toggle("Redefine", false, false)});
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const std::string name = a.text("name");
      if (blocks::find(c.doc(), name) && !a.on("Redefine")) throw GeometryError("there is a block called " + name + " already; choose another name, or Redefine=Yes to replace it everywhere");
      std::vector<Object> parts;
      for (auto id : a.objects("obj")) parts.push_back(*c.doc().get(refObject(id)));
      Plane base = c.cplane();
      base.origin = a.point("base");
      const LayoutId space = parts.front().space;
      const int id = blocks::define(c.doc(), name, parts, base, a.opt("Description"), a.opt("Url"));
      for (auto o : a.objects("obj")) c.doc().remove(refObject(o));
      Object u = blocks::use(c.doc(), id, blocks::onto(base));
      u.space = space;
      c.created.push_back(c.doc().add(std::move(u)));
      lastInserted = name;
      c.resultMessage = "Block " + name + " made from " + many(parts.size(), "object") + ". Insert puts more of it in the model.";
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "Insert", d.aliases = {"I", "InsertBlock"}, d.group = "Blocks";
    d.help = "Put a block, or a whole file as a block, into the model";
    d.inputs = {text("Block or file to insert"), pt("Insertion point")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("name")) {
        InputSpec s = a.doc.state().blocks.empty() ? keyed(text("File to insert"), "name") : blockChoice(a.doc, "Block to insert, or a file", "name", true);
        s.options = {Opt::toggle("LinkFile", false), Opt::list("LayerStyle", {"Active", "Reference"}, "Active"), Opt::list("IfNameTaken", {"Rename", "Replace", "Keep"}, "Rename")};
        s.options.back().remember = false;   // replacing is asked for each time
        return s;
      }
      if (!a.has("at"))
        return keyed(pt("Insertion point"), "at",
                     {Opt::number("Scale", "1", false), Opt::number("ScaleX", "1", false), Opt::number("ScaleY", "1", false), Opt::number("ScaleZ", "1", false),
                      Opt::number("Rotation", "0", false), Opt::toggle("PickScale", false, false), Opt::toggle("PickRotation", false, false), Opt::list("As", {"Block", "Group", "Objects"}, "Block")});
      if (a.on("PickScale") && !a.has("size")) return keyed(pt("Point whose distance from the insertion point is the scale"), "size");
      if (a.on("PickRotation") && !a.has("turn")) return keyed(pt("Point the block's X direction goes towards"), "turn");
      return std::nullopt;
    };
    auto matrix = [](const Answers& a, const Plane& cp) {
      double s = a.num("Scale", 1);
      if (a.on("PickScale") && a.isPoint("size")) s = (a.point("size") - a.point("at")).length();
      const double x = s * a.num("ScaleX", 1), y = s * a.num("ScaleY", 1), z = s * a.num("ScaleZ", 1);
      if (std::abs(x) < 1e-9 || std::abs(y) < 1e-9 || std::abs(z) < 1e-9) throw GeometryError("a scale of zero leaves nothing");
      double turn = a.num("Rotation", 0);
      if (a.on("PickRotation") && a.isPoint("turn")) {
        const Vec3 d = a.point("turn") - a.point("at");
        if (std::abs(d.dot(cp.xAxis)) + std::abs(d.dot(cp.yAxis)) > 1e-9) turn = std::atan2(d.dot(cp.yAxis), d.dot(cp.xAxis)) * 180 / M_PI;
      }
      return blocks::onto(planeAt(cp, a.point("at")), x, y, z, turn);
    };
    d.preview = [matrix](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.isPoint("at")) return;
      if (auto b = blocks::find(c.doc(), a.text("name"))) out.shapes.push_back(blocks::use(c.doc(), b->id, matrix(a, c.cplane())).shape);
    };
    d.run = [matrix](CommandContext& c) {
      const Answers a = c.a();
      std::string name = a.text("name");
      int id = 0;
      if (auto b = blocks::find(c.doc(), name)) id = b->id;
      else if (fileName(name)) {
        const std::string stem = std::filesystem::path(name).stem().string();
        auto same = blocks::find(c.doc(), stem);
        const std::string taken = a.opt("IfNameTaken");
        if (same && (taken == "Keep" || (same->file == name && taken != "Replace"))) id = same->id;   // the block there is
        else id = blocks::fromFile(c.doc(), name, taken == "Replace" ? stem : blocks::freeName(c.doc(), stem), a.on("LinkFile"),
                                  a.opt("LayerStyle") == "Reference");
      } else throw GeometryError("there is no block called " + name);
      auto def = blocks::find(c.doc(), id);
      lastInserted = def->name;
      ObjectId u = c.doc().add(blocks::use(c.doc(), id, matrix(a, c.cplane())));
      if (a.opt("As") == "Block") {
        c.created.push_back(u);
      } else {
        c.created = apart(c, u, false);
        if (a.opt("As") == "Group") {
          std::set<std::string> used;
          for (auto& [oid, o] : c.doc().state().objects) used.insert(o->groups.begin(), o->groups.end());
          std::string g;
          for (int i = 1; g.empty() || used.count(g); ++i) g = "Group" + std::to_string(i);
          for (auto oid : c.created) {
            Object o = *c.doc().get(oid);
            o.groups.push_back(g);
            c.doc().replace(oid, o);
          }
        }
      }
      c.resultMessage = "Inserted " + def->name;
      if (a.opt("As") == "Block")
        if (const auto k = blocks::attributes(c.doc(), id); !k.empty()) {
          std::string t;
          for (auto& x : k) t += (t.empty() ? "" : ", ") + (x.prompt.empty() ? x.key : x.prompt);
          c.print("Fill in under User text in its properties: " + t);
        }
    };
    add(r, d);
  }
  put(r, "ExplodeBlock", {}, "Take blocks apart down to plain objects", {objs("Blocks to explode", isBlock)}, [](CommandContext& c) {
    for (auto id : c.objects(0))
      for (auto n : apart(c, id, true)) c.created.push_back(n);
    c.resultMessage = many(c.created.size(), "object");
  });
  put(r, "BlockEdit", {"EditBlock", "Refedit"}, "Edit a block in place; every use of it follows", {obj1("Block to edit", isBlock)}, [](CommandContext& c) {
    auto u = c.doc().get(c.object(0));
    const std::string name = blocks::find(c.doc(), u->block->block)->name;
    blocks::beginEdit(c.doc(), c.object(0));
    c.resultMessage = "Editing " + name + ". What you draw now joins it. BlockEditEnd Save keeps the changes, BlockEditEnd Cancel drops them.";
  });
  put(r, "RemoveFromBlock", {}, "While editing a block in place, take objects out of it; they stay in the model", {objs("Objects to take out of the block")}, [](CommandContext& c) {
    const auto edit = c.doc().state().blockEdit;
    if (!edit) throw GeometryError("edit the block first (BlockEdit)");
    BlockEditing e = *edit;
    int n = 0;
    for (auto id : c.objects(0)) {
      const bool part = std::find(e.members.begin(), e.members.end(), refObject(id)) != e.members.end() || refObject(id) >= e.first;
      if (part && std::find(e.left.begin(), e.left.end(), refObject(id)) == e.left.end()) e.left.push_back(refObject(id)), ++n;
    }
    if (!n) throw GeometryError("those objects are not part of the block being edited");
    c.doc().editState("Remove from block", [&](Document::State& s) { s.blockEdit = e; });
    c.resultMessage = many(std::size_t(n), "object") + " taken out of the block";
  });
  put(r, "BlockEditEnd", {"Refclose"}, "Finish editing a block in place", {choice("Keep the changes", {"Save", "Cancel"}, "Save")}, [](CommandContext& c) {
    const bool keep = c.text(0) != "Cancel";
    const auto e = c.doc().state().blockEdit;
    blocks::endEdit(c.doc(), keep);
    c.resultMessage = keep ? "Saved; " + many(blocks::uses(c.doc(), e->block).size(), "use") + " of the block changed" : "The block is as it was";
  });
  {
    CommandDef d;
    d.name = "ReplaceBlock", d.group = "Blocks", d.help = "Swap blocks for another block, in the same places";
    d.inputs = {objs("Blocks to replace", isBlock), text("Block to put there")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("obj")) return keyed(objs("Blocks to replace", isBlock), "obj");
      if (!a.has("name")) return blockChoice(a.doc, "Block to put there", "name");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      auto b = blockNamed(c.doc(), a.text("name"));
      for (auto id : a.objects("obj")) setUse(c.doc(), id, b->id, c.doc().get(id)->block->at), c.created.push_back(id);
      c.resultMessage = many(c.created.size(), "block") + " now " + b->name;
    };
    add(r, d);
  }
  put(r, "BlockBasePoint", {}, "Set a block's base point where you click on one of its uses; every use stays where it is", {obj1("Block", isBlock), pt("New base point")},
      [](CommandContext& c) {
        const ObjectId id = c.object(0);
        const auto use = c.doc().get(id);
        const int def = use->block->block;
        const Vec3 q = blocks::apply(blocks::inverse(use->block->at), c.point(1));   // the point inside the block
        if (q.length() < 1e-9) return;
        const blocks::Matrix back{1, 0, 0, -q.x, 0, 1, 0, -q.y, 0, 0, 1, -q.z}, on{1, 0, 0, q.x, 0, 1, 0, q.y, 0, 0, 1, q.z};
        Transaction tx(c.doc(), "Block base point");
        blocks::edit(c.doc(), def, [&](BlockDef& d) {
          for (auto& m : d.objects) m = std::make_shared<const Object>(blocks::placed(c.doc(), *m, back));
        });
        // Where the block sits inside other blocks, and in the model, it moves the other way to stay put.
        const blocks::Matrix same{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (const auto& b : std::vector<BlockPtr>(c.doc().state().blocks)) {
          if (b->id == def || std::none_of(b->objects.begin(), b->objects.end(), [&](const ObjectPtr& m) { return m->block && m->block->block == def; })) continue;
          blocks::edit(c.doc(), b->id, [&](BlockDef& d) {
            for (auto& m : d.objects)
              if (m->block && m->block->block == def) {
                Object moved = *m;
                moved.block->at = blocks::then(on, moved.block->at);
                m = std::make_shared<const Object>(blocks::placed(c.doc(), moved, same));
              }
          });
        }
        for (const ObjectId u : blocks::uses(c.doc(), def)) setUse(c.doc(), u, def, blocks::then(on, c.doc().get(u)->block->at));
        c.created.push_back(id);
      });
  put(r, "BlockResetScale", {"ResetBlock"}, "Give blocks back the size they were made with", {objs("Blocks to reset", isBlock)}, [](CommandContext& c) {
    for (auto id : c.objects(0)) {
      auto at = c.doc().get(id)->block->at;
      Vec3 x{at[0], at[4], at[8]}, y{at[1], at[5], at[9]}, z{at[2], at[6], at[10]};
      const bool flipped = blocks::mirrored(at);
      x = x.normalized(), y = (y - x * y.dot(x)).normalized();
      Vec3 w = x.cross(y);
      if (flipped) w = -w;
      setUse(c.doc(), id, c.doc().get(id)->block->block, {x.x, y.x, w.x, at[3], x.y, y.y, w.y, at[7], x.z, y.z, w.z, at[11]});
      c.created.push_back(id);
    }
  });
  put(r, "CreateUniqueBlock", {}, "Give a use of a block a definition of its own", {objs("Blocks to make unique", isBlock)}, [](CommandContext& c) {
    std::map<int, int> fresh;
    for (auto id : c.objects(0)) {
      const BlockRef ref = *c.doc().get(id)->block;
      if (!fresh.count(ref.block)) {
        auto src = blocks::find(c.doc(), ref.block);
        std::vector<Object> parts;
        for (auto& m : src->objects) parts.push_back(*m);
        fresh[ref.block] = blocks::define(c.doc(), blocks::freeName(c.doc(), src->name + " 01"), parts, Plane::worldXY(), src->description, src->url);
      }
      setUse(c.doc(), id, fresh[ref.block], ref.at);
      c.created.push_back(id);
    }
    c.resultMessage = many(fresh.size(), "new block");
  });
  put(r, "AddObjectsToBlock", {}, "Move objects into a block; every use of it gets them", {obj1("Block to add to", isBlock), objs("Objects to add", canJoin)}, [](CommandContext& c) {
    const BlockRef ref = *c.doc().get(c.object(0))->block;
    auto def = blocks::find(c.doc(), ref.block);
    std::vector<Object> parts = blocks::members(c.doc(), *c.doc().get(c.object(0)), false);
    int n = 0;
    for (auto id : c.objects(1))
      if (id != c.object(0)) parts.push_back(*c.doc().get(id)), ++n;
    if (!n) throw GeometryError("pick objects other than the block itself");
    blocks::defineAt(c.doc(), def->name, parts, ref.at, def->description, def->url, def->file);
    for (auto id : c.objects(1))
      if (id != c.object(0)) c.doc().remove(id);
    c.created.push_back(c.object(0));
    c.resultMessage = many(std::size_t(n), "object") + " joined " + def->name;
  });
  {
    CommandDef d;
    d.name = "DeleteBlock", d.group = "Blocks", d.help = "Delete a block and every use of it";
    d.inputs = {text("Block to delete")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("name")) {
        auto s = blockChoice(a.doc, "Block to delete with all its uses", "name");
        s.defaultValue.clear();
        return s;
      }
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto b = blockNamed(c.doc(), c.a().text("name"));
      const auto n = blocks::uses(c.doc(), b->id).size();
      blocks::remove(c.doc(), b->id);
      c.resultMessage = "Deleted " + b->name + " and " + many(n, "use") + " of it";
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "RenameBlock", d.group = "Blocks", d.help = "Give a block another name";
    d.inputs = {text("Block to rename"), text("New name")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("name")) return blockChoice(a.doc, "Block to rename", "name");
      if (!a.has("to")) return keyed(text("New name"), "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto b = blockNamed(c.doc(), c.a().text("name"));
      const std::string to = c.a().text("to");
      blocks::edit(c.doc(), b->id, [&](BlockDef& x) { x.name = to; });
      c.resultMessage = b->name + " is now " + to;
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "DuplicateBlock", d.group = "Blocks", d.help = "Make a second block with the same contents under a new name";
    d.inputs = {text("Block to copy"), text("Name of the copy")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("name")) return blockChoice(a.doc, "Block to copy", "name");
      if (!a.has("to")) return keyed(text("Name of the copy", blocks::freeName(a.doc, a.text("name") + " 01")), "to");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto b = blockNamed(c.doc(), c.a().text("name"));
      const std::string to = c.a().text("to");
      if (blocks::find(c.doc(), to)) throw GeometryError("there is a block called " + to + " already");
      std::vector<Object> parts;
      for (auto& m : b->objects) parts.push_back(*m);
      blocks::define(c.doc(), to, parts, Plane::worldXY(), b->description, b->url);
      c.resultMessage = to + " is a copy of " + b->name;
    };
    add(r, d);
  }
  {
    CommandDef d;
    d.name = "ExportBlock", d.group = "Blocks", d.help = "Write what a block holds to a file of its own";
    d.inputs = {text("Block to export"), text("File to write")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("name")) return blockChoice(a.doc, "Block to export", "name");
      if (!a.has("file")) return keyed(text("File to write (.3dm, .step ...)"), "file");
      return std::nullopt;
    };
    d.modifiesDocument = false;
    d.run = [](CommandContext& c) {
      auto b = blockNamed(c.doc(), c.a().text("name"));
      const std::string file = c.a().text("file");
      // A model of its own with the block's parts in it, their layers, materials and inner blocks too.
      Document other;
      units::change(other, c.doc().state().units, false);
      std::map<int, int> done;
      const int brought = blocks::bring(other, c.doc().state(), b->id, done);
      const auto parts = blocks::find(other, brought)->objects;
      blocks::remove(other, brought);
      for (auto& part : parts) {
        Object o = *part;
        o.id = kNoObject;
        other.add(o);
      }
      io::exportFile(other, file);
      c.resultMessage = "Wrote " + b->name + " to " + file;
    };
    add(r, d);
  }
  put(r, "UpdateLinkedBlocks", {}, "Read the files of linked blocks again", {}, [](CommandContext& c) {
    int n = 0;
    for (auto& b : std::vector<BlockPtr>(c.doc().state().blocks))
      if (!b->file.empty()) blocks::update(c.doc(), b->id), ++n;
    c.resultMessage = n ? many(std::size_t(n), "linked block") + " read again" : "No block is linked to a file";
  });

  // ---- selecting
  auto select = [&](const std::string& name, const std::string& help, std::function<bool(const Object&)> which) {
    CommandDef d{name, {}, help, "Select", Persona::All, {}, [which](CommandContext& c) {
                   std::vector<ObjectId> ids;
                   for (auto& [id, o] : c.doc().state().objects)
                     if (o->block && c.doc().isSelectable(*o) && which(*o)) ids.push_back(id);
                   for (auto id : ids) c.doc().select(id);
                   c.resultMessage = many(ids.size(), "block") + " selected";
                 }};
    d.modifiesDocument = false;
    add(r, d);
  };
  select("SelBlockInstance", "Select every block", [](const Object&) { return true; });
  select("SelMirroredBlocks", "Select blocks that are mirrored", [](const Object& o) { return blocks::mirrored(o.block->at); });
  {
    CommandDef d;
    d.name = "SelBlockInstanceNamed", d.group = "Select", d.help = "Select every use of one block", d.modifiesDocument = false;
    d.inputs = {text("Block to select")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      needBlocks(a.doc);
      if (!a.has("name")) return blockChoice(a.doc, "Block to select", "name");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      auto b = blockNamed(c.doc(), c.a().text("name"));
      int n = 0;
      for (auto id : blocks::uses(c.doc(), b->id))
        if (c.doc().isSelectable(*c.doc().get(id))) c.doc().select(id), ++n;
      c.resultMessage = many(std::size_t(n), "use") + " of " + b->name + " selected";
    };
    add(r, d);
  }

  // ---- tidying
  {
    CommandDef d;
    d.name = "Purge", d.group = "File", d.help = "Delete blocks, layers, materials, styles and linetypes nothing uses";
    d.inputs = {choice("Delete what nothing uses", {"Purge"}, "Purge")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("accept"))
        return xf::accept({Opt::toggle("Blocks", true), Opt::toggle("Layers", true), Opt::toggle("Materials", true), Opt::toggle("AnnotationStyles", true), Opt::toggle("Linetypes", true),
                           Opt::toggle("HatchPatterns", true)},
                          "Delete what nothing uses. Enter to go on");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      std::vector<std::string> said;
      auto say = [&](std::size_t n, const std::string& one, const std::string& more = "") {
        if (n) said.push_back(many(n, one, more));
      };
      if (a.on("Blocks")) {
        std::size_t n = 0;
        for (bool again = true; again;) {
          again = false;
          for (auto& b : std::vector<BlockPtr>(c.doc().state().blocks))
            if (blocks::uses(c.doc(), b->id).empty() && !blocks::nestedUses(c.doc(), b->id) && !(c.doc().state().blockEdit && blocks::contains(c.doc(), c.doc().state().blockEdit->block, b->id)))
              blocks::remove(c.doc(), b->id), ++n, again = true;
        }
        say(n, "block");
      }
      // Everything in the document, members of blocks too.
      std::vector<ObjectPtr> all;
      for (auto& [id, o] : c.doc().state().objects) all.push_back(o);
      for (auto& b : c.doc().state().blocks) all.insert(all.end(), b->objects.begin(), b->objects.end());
      if (a.on("Layers")) {
        std::set<LayerId> keep{c.doc().state().currentLayer};
        for (auto& o : all) keep.insert(o->layer);
        for (bool grew = true; grew;) {
          grew = false;
          for (auto& l : c.doc().state().layers)
            if (keep.count(l.id) && l.parent != kNoLayer) grew |= keep.insert(l.parent).second;
        }
        std::size_t n = 0;
        c.doc().editState("Purge", [&](Document::State& s) { n = std::erase_if(s.layers, [&](const Layer& l) { return !keep.count(l.id); }); });
        say(n, "layer");
      }
      if (a.on("Materials")) {
        say(std::size_t(deleteUnusedMaterials(c.doc())), "material");
      }
      if (a.on("AnnotationStyles")) {
        std::set<std::string> keep{"Default", c.doc().state().annotationStyle};
        for (auto& o : all)
          if (o->annotation) keep.insert(o->annotation->style);
        std::size_t n = 0;
        c.doc().editState("Purge", [&](Document::State& s) { n = std::erase_if(s.annotationStyles, [&](const AnnotationStyle& x) { return !keep.count(x.name); }); });
        say(n, "annotation style");
      }
      std::set<std::string> lines, hatches;
      auto style = [&](const std::optional<SectionStyle>& s) {
        if (s) hatches.insert(s->hatch), lines.insert(s->boundaryLinetype);
      };
      for (auto& o : all) {
        lines.insert(o->plot.linetype);
        style(o->plot.section);
        if (o->drafting) hatches.insert(o->drafting->hatch), lines.insert(o->drafting->linetype);
      }
      for (auto& l : c.doc().state().layers) lines.insert(l.linetype), style(l.section);
      std::size_t n = 0, m = 0;
      c.doc().editState("Purge", [&](Document::State& s) {
        if (a.on("Linetypes")) n = std::erase_if(s.linetypes, [&](const Linetype& x) { return !lines.count(x.name); });
        if (a.on("HatchPatterns")) m = std::erase_if(s.hatches, [&](const HatchPattern& x) { return !hatches.count(x.name); });
      });
      say(n, "linetype"), say(m, "hatch pattern");
      std::string t;
      for (auto& x : said) t += (t.empty() ? "" : ", ") + x;
      c.resultMessage = t.empty() ? "Everything here is in use" : "Deleted " + t;
    };
    add(r, d);
  }
}

}  // namespace ak
