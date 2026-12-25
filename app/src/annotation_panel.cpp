// The Annotation Styles window, and the settings of selected dimensions, text and hatches in Properties.
#include "annotation_rows.hpp"
#include "app.hpp"
#include "prop_rows.hpp"

#include <akriti/annotation.hpp>
#include <akriti/draft/display.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <map>

namespace ak::app {

const std::vector<std::string>& fontFamilies() {
  static const std::vector<std::string> v = [] {
    std::vector<std::string> out{"Arial"};
    for (auto& f : draft::fontNames()) {
      std::string n = f.substr(0, f.rfind('.')), l = n;
      std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
      if (f.size() > 4 && f.compare(f.size() - 4, 4, ".shx") == 0) n = f;  // single-line letters keep their ending
      if (l != "arial") out.push_back(n);
    }
    return out;
  }();
  return v;
}

namespace {
using annotation::StyleField;


// One setting as a control. True when it was changed; the new value is in `value`.
bool control(const StyleField& f, std::string& value, std::map<std::string, std::string>& typing) {
  bool changed = false;
  ImGui::PushID(f.key.c_str());
  switch (f.kind) {
    case StyleField::Toggle: {
      bool on = value == "Yes";
      if (ImGui::Checkbox("##v", &on)) value = on ? "Yes" : "No", changed = true;
      break;
    }
    case StyleField::Font:
    case StyleField::List: {
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##v", value.c_str())) {
        for (auto& c : f.kind == StyleField::Font ? fontFamilies() : f.choices)
          if (ImGui::Selectable(c.c_str(), c == value)) value = c, changed = true;
        ImGui::EndCombo();
      }
      if (f.kind == StyleField::Font) {
        static std::map<std::string, bool> there;
        auto [it, fresh] = there.emplace(value, true);
        if (fresh) it->second = draft::fontThere(value);
        if (!it->second) {
          ImGui::TextDisabled("not on this computer");
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Another font is shown in its place. The name is kept.");
        }
      }
      break;
    }
    case StyleField::Colour: {
      Color c = Color::fromHex(value, Color{255, 255, 255});
      float v[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
      ImGui::ColorEdit3("##v", v, ImGuiColorEditFlags_NoInputs);
      if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemEdited())
        value = Color{std::uint8_t(v[0] * 255 + 0.5f), std::uint8_t(v[1] * 255 + 0.5f), std::uint8_t(v[2] * 255 + 0.5f)}.toHex(), changed = true;
      break;
    }
    default: {
      auto it = typing.find(f.key);
      std::string t = it == typing.end() ? value : it->second;
      ImGui::SetNextItemWidth(-1);
      ImGui::InputText("##v", &t, ImGuiInputTextFlags_AutoSelectAll);
      selectWholeOnDoubleClick();
      if (ImGui::IsItemActive()) typing[f.key] = t;
      else if (it != typing.end()) {
        typing.erase(it);
        if (t != value) value = t, changed = true;
      }
    }
  }
  ImGui::PopID();
  return changed;
}

// Which groups of settings mean something for a kind of annotation.
bool groupFits(const std::string& group, const std::string& kind) {
  const bool line = kind == "Linear" || kind == "Aligned" || kind == "Rotated" || kind == "ArcLength", round = kind == "Radius" || kind == "Diameter" || kind == "Jogged";
  if (group == "Text") return kind != "CentreMark";
  if (group == "Dimension lines") return line || round || kind == "Angle" || kind == "CentreMark";
  if (group == "Dimension text") return line || round || kind == "Angle";
  if (group == "Arrows") return line || round || kind == "Angle" || kind == "Leader" || kind == "Area" || kind == "CurveLength" || kind == "Volume";
  if (group == "Lengths" || group == "Second units" || group == "Tolerance") return line || round || kind == "Ordinate" || kind == "CurveLength" || (kind == "Angle" && group == "Tolerance");
  if (group == "Angles") return kind == "Angle";
  if (group == "Areas and volumes") return kind == "Area" || kind == "Volume";
  if (group == "Ordinates") return kind == "Ordinate";
  if (group == "Leaders") return kind == "Leader" || kind == "Area" || kind == "CurveLength" || kind == "Volume" || round;
  return true;
}

bool fieldFits(const std::string& key, const std::string& kind) {
  const bool round = kind == "Radius" || kind == "Diameter" || kind == "Jogged", dim = kind != "Text" && kind != "Table" && kind != "Leader" && kind != "Dot";
  if (key == "HorizontalAlign" || key == "VerticalAlign" || key == "WrapWidth") return !dim && kind != "Dot";
  if (key == "BaselineSpacing") return false;  // for dimensions yet to be drawn
  if (key == "CentreMark" || key == "CentreMarkSize") return round || kind == "CentreMark";
  if (key.rfind("Extension", 0) == 0 || key == "LineBeyond") return !round && kind != "CentreMark";
  if (key.rfind("RadialText", 0) == 0) return round;
  if (key == "TextPlace" || key == "TextAngle") return !round;
  if (key == "LeaderArrow" || key == "LeaderArrowSize") return kind == "Leader" || kind == "Area" || kind == "Volume" || kind == "CurveLength";
  return true;
}

// "Wrap at width (0 = no)" shows as "Wrap at width", the rest when the mouse is on it.
void label(const std::string& text, bool strong) {
  auto p = text.find(" (");
  const std::string shown = text.substr(0, p);
  if (strong) ImGui::TextUnformatted(shown.c_str());
  else ImGui::TextDisabled("%s", shown.c_str());
  if (ImGui::IsItemHovered() && (p != std::string::npos || ImGui::CalcTextSize(shown.c_str()).x > ImGui::GetColumnWidth())) ImGui::SetTooltip("%s", text.c_str());
}

void table(const char* id, const std::function<void()>& rows) {
  if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn("a", 0, 0.52f);
  ImGui::TableSetupColumn("b", 0, 0.40f);
  ImGui::TableSetupColumn("c", 0, 0.08f);
  rows();
  ImGui::EndTable();
}
}  // namespace

// ---- Properties of selected dimensions and text ------------------------------------------------

void App::annotationProperties() {
  std::vector<ObjectId> notes;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id); o && o->annotation) notes.push_back(id);
  if (notes.empty()) return;
  auto change = [&](const std::string& label, const std::function<void(Annotation&)>& f) {
    try {
      Transaction tx(doc_, label);
      for (auto id : notes) {
        Object m = *doc_.get(id);
        f(*m.annotation);
        annotation::resolve(doc_, *m.annotation);
        m.shape = drafting::build(*m.annotation);
        doc_.replace(id, m);
      }
    } catch (const std::exception& e) {
      print(e.what());
    }
  };
  const Annotation a = *doc_.get(notes[0])->annotation;
  const char* what = notes.size() > 1 ? "Text and dimensions" : a.kind == "Text" ? "Text" : a.kind == "Leader" ? "Leader" : a.kind == "Table" ? "Table" : a.kind == "Dot" ? "Dot" : "Dimension";
  if (!props::section(what)) return;

  if (notes.size() == 1 && a.kind != "CentreMark") {
    static ObjectId whose = kNoObject;
    static std::string words;
    static bool typing = false;
    if (!typing || whose != notes[0]) words = a.text, whose = notes[0];
    ImGui::InputTextMultiline("##words", &words, {-1, ImGui::GetTextLineHeight() * (a.kind == "Text" || a.kind == "Table" ? 5.f : 2.5f)});
    typing = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit() && words != a.text) change("Edit text", [&](Annotation& n) { n.text = words; });
    if (a.kind != "Dot") {
      // What was picked in the box, kept for the menu below.
      static int from = 0, to = 0;
      if (typing) {
        if (auto* t = ImGui::GetInputTextState(ImGui::GetItemID()); t && t->HasSelection()) from = std::min(t->GetSelectionStart(), t->GetSelectionEnd()), to = std::max(t->GetSelectionStart(), t->GetSelectionEnd());
        else from = to = 0;
      }
      if (ImGui::SmallButton("Letters")) ImGui::OpenPopup("letters");
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bold, italic, underlined, stacked figures and capitals, for the words picked above or for all of them");
      if (ImGui::BeginPopup("letters")) {
        auto on = [&](const std::function<std::string(const std::string&)>& f) {
          change("Edit text", [&](Annotation& n) {
            const std::size_t size = n.text.size(), lo = from < to ? std::min(std::size_t(from), size) : 0, hi = from < to ? std::min(std::size_t(to), size) : size;
            n.text = n.text.substr(0, lo) + f(n.text.substr(lo, hi - lo)) + n.text.substr(hi);
          });
          from = to = 0;
        };
        auto tag = [&](const char* name, const char* t) {
          if (ImGui::MenuItem(name)) on([&](const std::string& s) { return "<" + std::string(t) + ">" + s + "</" + t + ">"; });
        };
        // Capitals of plain words only: fields and marks keep theirs.
        auto capitals = [](bool up) {
          return [up](std::string s) {
            for (std::size_t i = 0; i < s.size(); ++i) {
              if (s.compare(i, 2, "%<") == 0) i = std::min(s.find(">%", i), s.size() - 1);
              else if (s[i] == '<') i = std::min(s.find('>', i), s.size() - 1);
              else s[i] = char(up ? std::toupper((unsigned char)s[i]) : std::tolower((unsigned char)s[i]));
            }
            return s;
          };
        };
        tag("Bold", "b"), tag("Italic", "i"), tag("Underlined", "u");
        if (ImGui::MenuItem("Stacked figures: 1/2")) on([](const std::string& s) { return "[[" + (s.find('/') == std::string::npos ? s + "/2" : s) + "]]"; });
        ImGui::Separator();
        if (ImGui::MenuItem("CAPITALS")) on(capitals(true));
        if (ImGui::MenuItem("small letters")) on(capitals(false));
        ImGui::EndPopup();
      }
      ImGui::SameLine();
      auto more = [&](const std::string& s) { change("Edit text", [&](Annotation& n) { n.text += s; }); };
      if (ImGui::SmallButton("Field")) ImGui::OpenPopup("field");
      if (ImGui::BeginPopup("field")) {
        std::string group;
        bool open = false;
        for (auto& f : annotation::fieldList()) {
          if (f.group != group) {
            if (open) ImGui::EndMenu();
            open = ImGui::BeginMenu((group = f.group).c_str());
          }
          // Those about an object ask for it.
          if (open && ImGui::MenuItem(f.name.c_str())) runCommandLine("InsertField #" + std::to_string(notes[0]) + " \"" + f.name + "\"");
        }
        if (open) ImGui::EndMenu();
        ImGui::EndPopup();
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("Symbol")) ImGui::OpenPopup("symbol");
      if (ImGui::BeginPopup("symbol")) {
        static const std::pair<const char*, const char*> signs[] = {{"\xC2\xB0", "Degrees"}, {"\xC3\x98", "Diameter"}, {"\xC2\xB1", "Plus or minus"}, {"\xC2\xB2", "Squared"},
                                                                    {"\xC2\xB3", "Cubed"}, {"\xC3\x97", "Times"}, {"\xC2\xB5", "Micro"}, {"\xC2\xA9", "Copyright"}, {"\xC2\xAE", "Registered"}};
        for (auto& [s, n] : signs)
          if (ImGui::MenuItem((std::string(s) + "  " + n).c_str())) more(s);
        ImGui::EndPopup();
      }
    }
    if (drafting::isDimension(a)) ImGui::TextDisabled("<> is the measured figure: %s", a.display.c_str());
  }
  if (!props::begin("notestyle")) return;
  props::row("Style");
  if (ImGui::BeginCombo("##style", a.style.c_str())) {
    for (auto& s : annotation::styles(doc_))
      if (ImGui::Selectable(s.name.c_str(), s.name == a.style)) change("Annotation style", [&](Annotation& n) { n.style = s.name; });
    ImGui::EndCombo();
  }
  props::end();
  if (ImGui::Button("Edit styles")) showStyles_ = true;
  if (!a.overrides.empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Back to style")) change("Back to style", [](Annotation& n) { n.overrides.clear(); });
    if (notes.size() == 1 && a.kind != "Dot") {
      ImGui::SameLine();
      if (ImGui::Button("Style...")) ImGui::OpenPopup("into style");
      if (ImGui::BeginPopup("into style")) {
        if (ImGui::MenuItem(("Change " + a.style + " to match").c_str())) runCommandLine("UpdateAnnotationStyle #" + std::to_string(notes[0]));
        if (ImGui::MenuItem("Save as a new style")) runCommandLine("SaveAnnotationStyle #" + std::to_string(notes[0]) + " \"" + annotation::freeName(doc_, a.style + " copy") + "\"");
        ImGui::EndPopup();
      }
    }
  }
  if (a.textAt) {
    ImGui::SameLine();
    if (ImGui::Button("Recentre text")) change("Recentre text", [](Annotation& n) { n.textAt.reset(); });
  }
  static std::map<std::string, std::string> typing;
  notes::settingRows(a.kind, typing, [&](const std::string& k) { return annotation::value(a, k); }, [&](const std::string& k) { return a.overrides.count(k) > 0; },
                     [&](const StyleField& f, const std::string& v) { change(f.label, [&](Annotation& n) { annotation::override_(n, f.key, v); }); },
                     [&](const StyleField& f) { change(f.label, [&](Annotation& n) { n.overrides.erase(f.key); }); });
}

namespace notes {
void settingRows(const std::string& kind, std::map<std::string, std::string>& typing, const std::function<std::string(const std::string&)>& value,
                 const std::function<bool(const std::string&)>& own, const std::function<void(const StyleField&, const std::string&)>& change,
                 const std::function<void(const StyleField&)>& back) {
  std::string group;
  for (auto& f : annotation::styleFields()) {
    if (f.group == group) continue;
    group = f.group;
    if (!groupFits(group, kind)) continue;
    if (!ImGui::TreeNodeEx(group.c_str(), group == "Text" ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
    table("settings", [&] {
      for (auto& s : annotation::styleFields()) {
        if (s.group != group || !fieldFits(s.key, kind)) continue;
        const bool mine = own(s.key);
        std::string v = value(s.key);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        label(s.label, mine);
        ImGui::TableNextColumn();
        if (control(s, v, typing)) change(s, v);
        ImGui::TableNextColumn();
        if (mine) {
          ImGui::PushID(s.key.c_str());
          if (ImGui::SmallButton("x")) back(s);
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to the style's setting");
          ImGui::PopID();
        }
      }
    });
    ImGui::TreePop();
  }
}

void sample(const AnnotationStyle& style, ImVec2 size) {
  using namespace draft;
  // Drawn at a size that fits whatever the sizes of the style are.
  static AnnotationStyle was;
  static std::vector<Piece> pieces;
  static Box2 box;
  static double pixel = 0;
  static ImVec2 last{0, 0};
  if (pieces.empty() || !(was == style) || last.x != size.x || last.y != size.y) {
    was = style, last = size;
    Tables t;
    std::vector<Entity> es;
    try {
      t.dimStyles = {dimStyleFrom(t, "s", style.set)};
    } catch (const std::exception&) {
    }
    t.dimStyles[0].name = "s";
    const double u = std::max(1e-6, t.dimStyles[0].text * t.dimStyles[0].scale);
    es = {makePolyline({{0, 0}, {u * 22, 0}, {u * 22, u * 7}, {u * 13, u * 13}, {0, u * 13}}, true), makeCircle({u * 7, u * 6}, u * 3)};
    auto dim = [&](const char* kind, std::vector<P2> v, double turn = 0) {
      Entity e;
      e.type = std::string(kind) == "Leader" ? EType::Leader : EType::Dimension;
      e.dim = kind, e.style = "s", e.rotation = turn, e.height = 0;
      if (e.type == EType::Leader) e.text = "Note", e.dim.clear();
      for (P2 q : v) e.v.push_back({q});
      es.push_back(e);
    };
    dim("Linear", {{0, 0}, {u * 22, 0}, {u * 8, -u * 5}});
    dim("Linear", {{0, 0}, {0, u * 13}, {-u * 5, u * 5}}, kPi / 2);
    dim("Aligned", {{u * 22, u * 7}, {u * 13, u * 13}, {u * 20.5, u * 14.5}});
    dim("Radius", {{u * 7, u * 6}, {u * 10, u * 6}, {u * 12, u * 9}});
    dim("Leader", {{u * 22, u * 3}, {u * 26, u * 7}});
    box = {};
    for (auto& e : es) box.add(boundsIn(e, t));
    const double pad = 12 * props::px();
    pixel = std::max((box.hi.x - box.lo.x) / std::max(10.0, size.x - 2 * pad), (box.hi.y - box.lo.y) / std::max(10.0, size.y - 2 * pad));
    DisplayOptions o;
    o.pixel = pixel;
    o.background = 0xFF302821;
    pieces.clear();
    for (std::size_t i = 0; i < es.size(); ++i) es[i].props.color = i < 2 ? 4 : 7, display(es[i], t, o, pieces);
  }
  const ImVec2 p = ImGui::GetCursorScreenPos();
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, IM_COL32(33, 40, 48, 255), 4 * props::px());
  auto at = [&](float x, float y) { return ImVec2(p.x + size.x / 2 + float((double(x) - box.center().x) / pixel), p.y + size.y / 2 - float((double(y) - box.center().y) / pixel)); };
  dl->PushClipRect(p, {p.x + size.x, p.y + size.y}, true);
  for (auto& g : pieces) {
    if (g.width > 0) dl->AddLine(at(g.x0, g.y0), at(g.x1, g.y1), g.rgba, 1.2f);
    else dl->AddQuadFilled(at(g.x0, g.y0), at(g.x1, g.y1), at(g.x2, g.y2), at(g.x3, g.y3), g.rgba);
  }
  dl->PopClipRect();
  ImGui::Dummy(size);
}

void styleBody(const StyleBook& book, StyleState& st, float u) {
  auto all = book.list();
  std::string& sel = st.selected;
  if (std::none_of(all.begin(), all.end(), [&](auto& s) { return s.name == sel; })) sel = book.current(), st.renaming = false;
  auto attempt = [&](const std::function<void()>& f) {
    try {
      f();
    } catch (const std::exception& e) {
      book.say(e.what());
    }
  };
  auto taken = [&](const std::string& n) { return std::any_of(all.begin(), all.end(), [&](auto& s) { return draft::sameName(s.name, n); }); };
  auto freeName = [&](const std::string& base) {
    if (!taken(base)) return base;
    for (int i = 2;; ++i)
      if (auto n = base + " " + std::to_string(i); !taken(n)) return n;
  };
  ImGui::BeginChild("list", {190 * u, 0}, ImGuiChildFlags_Borders);
  const float room = ImGui::GetContentRegionAvail().y - (book.bring ? 6 : 5) * ImGui::GetFrameHeightWithSpacing() - 8 * u;
  ImGui::BeginChild("names", {0, std::max(room, 60 * u)});
  for (auto& s : all) {
    if (st.renaming && s.name == sel) {
      ImGui::SetNextItemWidth(-1);
      if (st.typed == sel) ImGui::SetKeyboardFocusHere();
      if (ImGui::InputText("##rename", &st.typed, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
        attempt([&] { book.rename(sel, st.typed), sel = st.typed; });
        st.renaming = false;
      }
      continue;
    }
    if (ImGui::Selectable((s.name + (s.name == book.current() ? "  (current)" : "")).c_str(), s.name == sel, ImGuiSelectableFlags_AllowDoubleClick)) {
      sel = s.name, st.renaming = false;
      if (ImGui::IsMouseDoubleClicked(0)) attempt([&] { book.use(sel); });
    }
  }
  ImGui::EndChild();
  ImGui::Separator();
  if (ImGui::Button("Use for new ones", {-1, 0})) attempt([&] { book.use(sel); });
  if (ImGui::Button("New", {-1, 0})) ImGui::OpenPopup("new style");
  if (ImGui::BeginPopup("new style")) {
    ImGui::TextDisabled("Start from");
    for (auto& s : annotation::starters())
      if (ImGui::MenuItem(s.name.c_str())) attempt([&] {
          AnnotationStyle k = s;
          k.name = freeName(s.name);
          book.put(k);
          sel = k.name;
        });
    ImGui::EndPopup();
  }
  if (ImGui::Button("Copy", {-1, 0})) attempt([&] {
      for (AnnotationStyle k : all)
        if (k.name == sel) {
          k.name = freeName(sel + " copy");
          book.put(k);
          sel = k.name;
          break;
        }
    });
  if (book.bring && ImGui::Button("From a file", {-1, 0})) book.bring();
  ImGui::BeginDisabled(sel == "Default");
  if (ImGui::Button("Rename", {-1, 0})) st.renaming = true, st.typed = sel;
  if (ImGui::Button("Delete", {-1, 0})) attempt([&] { book.remove(sel), sel = "Default"; });
  ImGui::EndDisabled();
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginGroup();
  AnnotationStyle now;
  for (auto& k : book.list()) if (k.name == sel) now = k;
  sample(now, {ImGui::GetContentRegionAvail().x, 190 * u});
  ImGui::BeginChild("settings", {0, 0}, ImGuiChildFlags_Borders);
  std::string group;
  for (auto& f : annotation::styleFields()) {
    if (f.group == group) continue;
    group = f.group;
    if (!ImGui::CollapsingHeader(group.c_str(), group == "Text" ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
    table("fields", [&] {
      for (auto& s : annotation::styleFields()) {
        if (s.group != group) continue;
        auto it = now.set.find(s.key);
        std::string v = it == now.set.end() ? s.standard : it->second;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        label(s.label, true);
        ImGui::TableNextColumn();
        if (control(s, v, st.typing)) attempt([&] {
            AnnotationStyle k = now;
            k.set[s.key] = annotation::checked(s, v);
            book.put(k);
          });
      }
    });
  }
  ImGui::EndChild();
  ImGui::EndGroup();
}
}  // namespace notes

// ---- the styles window ---------------------------------------------------------------------------

void App::stylesWindow() {
  if (!showStyles_) return;
  const float u = uiPx();
  if (!views_.empty()) ImGui::SetNextWindowPos({views_[0].pos.x + 30 * u, views_[0].pos.y + 30 * u}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({680 * u, 620 * u}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Annotation styles", &showStyles_)) {
    static notes::StyleState state;
    notes::StyleBook book;
    book.list = [&] { return annotation::styles(doc_); };
    book.current = [&] { return doc_.state().annotationStyle; };
    book.use = [&](const std::string& n) { annotation::setCurrent(doc_, n); };
    book.put = [&](const AnnotationStyle& s) { annotation::put(doc_, s); };
    book.rename = [&](const std::string& a, const std::string& b) { annotation::rename(doc_, a, b); };
    book.remove = [&](const std::string& n) { annotation::remove(doc_, n); };
    book.say = [&](const std::string& s) { print(s); };
    book.bring = [&] { runCommandLine("ImportAnnotationStyles"); };
    notes::styleBody(book, state, u);
  }
  ImGui::End();
}

// Window commands of this file.
bool App::notesCommand(const std::string& line) {
  std::string head = line.substr(0, line.find(' '));
  std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (head != "annotationstyles" && head != "dimstyles") return false;
  showStyles_ = true;
  return true;
}

}  // namespace ak::app
