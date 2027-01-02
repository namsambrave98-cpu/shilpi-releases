// Lights in the model, the sun, what is round the model, the ground, and settings for pictures.
#include "xform.hpp"

#include <akriti/lighting.hpp>
#include <akriti/materials.hpp>
#include <akriti/surfaces.hpp>

#include <algorithm>
#include <cmath>

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;

namespace {

bool isLight(const Object& o) { return o.light.has_value(); }
std::string say(double x, int digits = 4) { return fmt(x, digits); }

double modelSize(const Document& d) {
  BBox b;
  for (auto& [id, o] : d.state().objects)
    if (!o->light) b.add(geom::boundingBox(o->shape));
  return b.valid() ? std::max(b.diagonal(), 1.0) : 2000;
}

ObjectId place(CommandContext& c, LightSource::Kind k, const lighting::Shape& s, double reach, const std::string& name) {
  Object o = lighting::make(k, s, modelSize(c.doc()) * 0.02);
  o.light->reach = std::max(reach, 1.0);
  o.name = name;
  const ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

Color colorFrom(const std::string& s, const Color& now) {
  if (s.empty()) return now;
  if (s[0] == '#') return Color::fromHex(s);
  int r = 0, g = 0, b = 0;
  if (std::sscanf(s.c_str(), "%d,%d,%d", &r, &g, &b) == 3) return Color{std::uint8_t(std::clamp(r, 0, 255)), std::uint8_t(std::clamp(g, 0, 255)), std::uint8_t(std::clamp(b, 0, 255))};
  // Warmth in kelvin, as on a lamp's box: 2700 warm, 4000 neutral, 6500 daylight.
  if (const double k = std::atof(s.c_str()); k >= 1000 && k <= 40000) {
    const double t = k / 100;
    const double red = t <= 66 ? 255 : 329.7 * std::pow(t - 60, -0.1332), green = t <= 66 ? 99.47 * std::log(t) - 161.12 : 288.12 * std::pow(t - 60, -0.0755),
                 blue = t >= 66 ? 255 : t <= 19 ? 0 : 138.52 * std::log(t - 10) - 305.04;
    auto q = [](double v) { return std::uint8_t(std::lround(std::clamp(v, 0.0, 255.0))); };
    return {q(red), q(green), q(blue)};
  }
  throw GeometryError("give a colour as #ffcc88 or 255,204,136, or a lamp's warmth such as 2700");
}

}  // namespace

void registerLightCommands(CommandRegistry& r) {
  using Next = std::optional<InputSpec>;
  auto flow = [&](CommandDef d, std::function<Next(const Answers&)> next) {
    d.next = std::move(next);
    add(r, d);
  };
  add(r, {"PointLight", {}, "A light that shines all round", "Render", Persona::Model, {pt("Where the light is")}, [](CommandContext& c) {
            lighting::Shape s;
            s.at = c.point(0);
            place(c, LightSource::Point, s, modelSize(c.doc()) * 0.6, "Point light");
          }});
  add(r, {"Spotlight", {}, "A light that shines in a cone", "Render", Persona::Model, {pt("Middle of what it lights"), num("Radius of what it lights", "500"), pt("Where the light is")}, [](CommandContext& c) {
            const Vec3 to = c.point(0), at = c.point(2);
            const double rad = c.number(1), len = (to - at).length();
            if (!(rad > 0) || len < 1e-6) throw GeometryError("the light needs some distance from what it lights, and a radius");
            lighting::Shape s;
            s.at = at, s.dir = (to - at) / len, s.length = len, s.cosRim = std::cos(std::atan2(rad, len));
            place(c, LightSource::Spot, s, len, "Spotlight");
          }});
  add(r, {"DirectionalLight", {}, "Light from one direction everywhere, like a second sun", "Render", Persona::Model, {pt("Where the light comes from"), pt("Where it shines to")}, [](CommandContext& c) {
            const Vec3 d = c.point(1) - c.point(0);
            if (d.length() < 1e-6) throw GeometryError("pick two different points");
            lighting::Shape s;
            s.at = c.point(0), s.length = d.length(), s.dir = d / d.length();
            place(c, LightSource::Directional, s, s.length, "Directional light");
          }});
  add(r, {"LinearLight", {}, "A line that shines, such as a tube or an LED strip", "Render", Persona::Model, {pt("Start of the light"), pt("End of the light")}, [](CommandContext& c) {
            const Vec3 d = c.point(1) - c.point(0);
            if (d.length() < 1e-6) throw GeometryError("pick two different points");
            lighting::Shape s;
            s.at = (c.point(0) + c.point(1)) * 0.5, s.u = d * 0.5;
            place(c, LightSource::Linear, s, modelSize(c.doc()) * 0.4, "Linear light");
          }});
  add(r, {"RectangularLight", {}, "A panel that shines, such as a window or a softbox", "Render", Persona::Model, {pt("Corner of the panel"), pt("Corner across from it"), choice("Shines", {"Down", "Up"}, "Down")}, [](CommandContext& c) {
            const Plane cp = c.cplane();
            const Vec3 a = c.point(0), d = c.point(1) - a;
            lighting::Shape s;
            s.u = cp.xAxis * (d.dot(cp.xAxis) / 2), s.v = cp.yAxis * (d.dot(cp.yAxis) / 2);
            if (s.u.length() < 1e-6 || s.v.length() < 1e-6) throw GeometryError("pick two corners across from each other");
            s.at = a + s.u + s.v, s.dir = cp.normal() * (c.text(2) == "Up" ? 1.0 : -1.0), s.length = std::max(s.u.length(), s.v.length());
            place(c, LightSource::Rectangular, s, modelSize(c.doc()) * 0.6, "Rectangular light");
          }});
  add(r, {"SelLight", {}, "Select all lights", "Select", Persona::Model, {}, [](CommandContext& c) {
            std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
            int n = 0;
            for (auto id : c.doc().objectIds())
              if (auto o = c.doc().get(id); o->light && c.doc().isSelectable(*o)) ids.push_back(id), ++n;
            c.doc().selectOnly(ids);
            c.resultMessage = std::to_string(n) + (n == 1 ? " light added to the selection" : " lights added to the selection");
          }});
  flow({"LightProperties", {}, "Change lights: on or off, strength, colour, rim", "Render", Persona::Model, {objs("Lights to change", isLight)}, [](CommandContext& c) {
          const Answers a = c.a();
          for (auto ref : a.objects("lights")) {
            Object o = *c.doc().get(refObject(ref));
            auto& l = *o.light;
            l.on = a.on("On"), l.power = std::max(0.0, a.num("Power", l.power)), l.reach = std::max(1.0, a.num("FullAt", l.reach)), l.hardness = std::clamp(a.num("Hardness", l.hardness), 0.0, 100.0), l.shadow = std::clamp(a.num("Shadow", l.shadow), 0.0, 100.0);
            l.color = colorFrom(a.opt("Color"), l.color);
            c.doc().replace(o.id, o), c.created.push_back(o.id);
          }
        }},
       [](const Answers& a) -> Next {
         if (!a.has("lights")) return xf::keyed(objs("Lights to change", isLight), "lights");
         if (a.has("accept")) return std::nullopt;
         const auto o = a.doc.get(refObject(a.objects("lights").front()));
         const LightSource l = o && o->light ? *o->light : LightSource{};
         return xf::accept({Opt::toggle("On", l.on, false), Opt::number("Power", say(l.power), false).as("Strength, percent"), Opt::text("Color", l.color.toHex(), false).as("Colour, or warmth such as 2700"),
                            Opt::number("FullAt", say(l.reach), false).as("As bright as the sun this far away, mm"), Opt::number("Hardness", say(l.hardness), false).as("Spotlight's rim, percent sharp"), Opt::number("Shadow", say(l.shadow), false).as("Darkness of shadows, percent")});
       });
  add(r, {"EditLightByHighlight", {}, "Move a light so that its highlight falls where you click, seen from this view", "Render", Persona::Model,
          {obj1("Light to move", isLight), obj1("Surface that shows the highlight", hasFaces), pt("Where the highlight should be")}, [](CommandContext& c) {
            const Object o = *c.doc().get(refObject(c.object(0)));
            const auto s = lighting::read(o);
            if (!s) throw GeometryError("that light could not be read");
            const auto f = srf::frameAt(shapeOfRef(c.doc(), c.object(1)), c.point(2));
            const auto& v = c.a().view;
            Vec3 look = v.perspective ? (v.eye - f.origin).normalized() : v.screen.normal(), n = f.normal;
            if (n.dot(look) < 0) n = n * -1.0;
            const Vec3 to = (n * (2 * n.dot(look)) - look).normalized();   // from the surface towards the light
            const double far = o.light->kind == LightSource::Spot || o.light->kind == LightSource::Directional ? s->length : std::max((s->at - f.origin).length(), 1.0);
            lighting::Shape t = *s;
            t.at = f.origin + to * far, t.dir = to * -1.0, t.length = o.light->kind == LightSource::Rectangular ? s->length : far;
            if (o.light->kind == LightSource::Rectangular) {
              t.u = (std::abs(t.dir.z) < 0.95 ? Vec3{0, 0, 1}.cross(t.dir) : Vec3{1, 0, 0}.cross(t.dir)).normalized() * s->u.length();
              t.v = t.dir.cross(t.u).normalized() * s->v.length();
            }
            Object q = lighting::make(o.light->kind, t, modelSize(c.doc()) * 0.02), k = o;
            k.shape = q.shape;
            c.doc().replace(o.id, k), c.created.push_back(o.id);
          }});

  // ---- settings of the document: the app shows them on a panel; typed with options they need none
  flow({"Sun", {}, "The sun: by direction, or by place, day and hour", "Render", Persona::Model, {text("Options")}, [](CommandContext& c) {
          const Answers a = c.a();
          auto s = lighting::sun(c.doc());
          s.on = a.on("On"), s.byHand = a.opt("By") == "Direction";
          s.azimuth = a.num("Azimuth", s.azimuth), s.altitude = std::clamp(a.num("Altitude", s.altitude), -90.0, 90.0);
          int y = 0, m = 0, d = 0;
          if (std::sscanf(a.opt("Day").c_str(), "%d-%d-%d", &y, &m, &d) == 3 && m >= 1 && m <= 12 && d >= 1 && d <= 31) s.year = y, s.month = m, s.day = d;
          else throw GeometryError("give the day as 2026-06-21");
          s.hours = std::clamp(a.num("Hour", s.hours), 0.0, 24.0), s.zone = a.num("Zone", s.zone);
          s.latitude = std::clamp(a.num("Latitude", s.latitude), -90.0, 90.0), s.longitude = std::clamp(a.num("Longitude", s.longitude), -180.0, 180.0);
          s.north = a.num("North", s.north), s.strength = std::max(0.0, a.num("Strength", s.strength));
          lighting::setSun(c.doc(), s);
          double az = s.azimuth, al = s.altitude;
          if (!s.byHand) lighting::solarPosition(s, az, al);
          c.resultMessage = !s.on ? "The sun is off" : "The sun stands " + say(al, 1) + " degrees high, " + say(az, 1) + " degrees from north" + (al <= 0 ? ": it has set" : "");
        }},
       [](const Answers& a) -> Next {
         if (a.has("accept")) return std::nullopt;
         const auto s = lighting::sun(a.doc);
         auto n = [](const char* k, double v, const char* label) { return Opt::number(k, say(v), false).as(label); };
         auto by = Opt::list("By", {"Direction", "Time"}, s.byHand ? "Direction" : "Time");
         by.remember = false;
         char day[40];
         std::snprintf(day, sizeof day, "%04d-%02d-%02d", s.year, s.month, s.day);
         return xf::accept({Opt::toggle("On", s.on, false), by, n("Azimuth", s.azimuth, "Degrees from north, clockwise"), n("Altitude", s.altitude, "Degrees above the horizon"), Opt::text("Day", day, false), n("Hour", s.hours, "Hour, 14.5 is half past two"),
                            n("Zone", s.zone, "Hours ahead of UTC"), n("Latitude", s.latitude, "Latitude"), n("Longitude", s.longitude, "Longitude"), n("North", s.north, "Degrees from the model's Y to north"), n("Strength", s.strength, "Strength, percent")});
       });
  flow({"Environments", {}, "What is round the model: a studio, a sky, a colour or a panorama picture", "Render", Persona::Model, {text("Options")}, [](CommandContext& c) {
          const Answers a = c.a();
          auto s = lighting::surroundings(c.doc());
          const std::string k = a.opt("Kind"), pic = a.opt("Picture");
          for (int i = 0; i < 5; ++i)
            if (k == lighting::surroundingsName(lighting::Surroundings::Kind(i))) s.kind = lighting::Surroundings::Kind(i);
          if (!pic.empty() && pic != "none" && pic != s.picture) s.picture = keepPicture(c.doc(), pic), s.kind = lighting::Surroundings::Picture;
          if (s.kind == lighting::Surroundings::Picture && s.picture.empty()) throw GeometryError("give a panorama picture: Picture=<file>");
          s.top = colorFrom(a.opt("Top"), s.top), s.bottom = colorFrom(a.opt("Bottom"), s.bottom), s.strength = std::max(0.0, a.num("Strength", s.strength)), s.turn = a.num("Turn", s.turn);
          lighting::setSurroundings(c.doc(), s);
        }},
       [](const Answers& a) -> Next {
         if (a.has("accept")) return std::nullopt;
         const auto s = lighting::surroundings(a.doc);
         auto kind = Opt::list("Kind", {"Studio", "Sky", "Plain", "Gradient", "Picture"}, lighting::surroundingsName(s.kind));
         kind.remember = false;
         return xf::accept({kind, Opt::text("Top", s.top.toHex(), false).as("Colour above"), Opt::text("Bottom", s.bottom.toHex(), false).as("Colour below"), Opt::text("Picture", s.picture.empty() ? "none" : s.picture, false).as("Panorama picture"),
                            Opt::number("Strength", say(s.strength), false).as("Strength, percent"), Opt::number("Turn", say(s.turn), false).as("Turned by, degrees")});
       });
  flow({"GroundPlane", {}, "The ground under the model in Rendered views and pictures", "Render", Persona::Model, {text("Options")}, [](CommandContext& c) {
          const Answers a = c.a();
          auto g = lighting::ground(c.doc());
          g.on = a.on("On"), g.automatic = a.on("Automatic"), g.height = a.num("Height", g.height), g.shadowOnly = a.on("ShadowOnly");
          const std::string m = a.opt("Material");
          g.material = m.empty() || m == "none" ? "" : ensureMaterial(c.doc(), m);
          if (g.material.empty() && !m.empty() && m != "none") throw GeometryError("there is no material called " + m);
          lighting::setGround(c.doc(), g);
        }},
       [](const Answers& a) -> Next {
         if (a.has("accept")) return std::nullopt;
         const auto g = lighting::ground(a.doc);
         const auto m = documentMaterial(a.doc, g.material);
         return xf::accept({Opt::toggle("On", g.on, false), Opt::toggle("Automatic", g.automatic, false).as("Under the lowest object"), Opt::number("Height", say(g.height), false), Opt::text("Material", m && !g.material.empty() ? m->name : "none", false),
                            Opt::toggle("ShadowOnly", g.shadowOnly, false).as("Shows only shadows")});
       });
  flow({"RenderSettings", {}, "Size and quality of pictures made with Render", "Render", Persona::Model, {text("Options")}, [](CommandContext& c) {
          const Answers a = c.a();
          auto s = lighting::settings(c.doc());
          s.width = int(std::clamp(a.num("Width", s.width), 0.0, 16384.0)), s.height = int(std::clamp(a.num("Height", s.height), 0.0, 16384.0)), s.passes = int(std::clamp(a.num("Passes", s.passes), 1.0, 100000.0)), s.bounces = int(std::clamp(a.num("Bounces", s.bounces), 1.0, 64.0));
          s.clean = a.on("Clean"), s.clearBackground = a.on("ClearBackground"), s.exposure = std::clamp(a.num("Exposure", s.exposure), -20.0, 20.0), s.focus = std::max(0.0, a.num("Focus", s.focus)), s.aperture = std::max(0.0, a.num("Lens", s.aperture));
          lighting::setSettings(c.doc(), s);
        }},
       [](const Answers& a) -> Next {
         if (a.has("accept")) return std::nullopt;
         const auto s = lighting::settings(a.doc);
         auto n = [](const char* k, double v, const char* label) { return Opt::number(k, say(v), false).as(label); };
         return xf::accept({n("Width", s.width, "Width in pixels, 0 as the view"), n("Height", s.height, "Height in pixels, 0 as the view"), n("Passes", s.passes, "Rays for each pixel"), n("Bounces", s.bounces, "Times light is passed on"), Opt::toggle("Clean", s.clean, false).as("Take the last noise away"),
                            Opt::toggle("ClearBackground", s.clearBackground, false).as("See-through background"), n("Exposure", s.exposure, "Brighter or darker, stops"), n("Focus", s.focus, "Sharp at this distance, mm; 0 everything"), n("Lens", s.aperture, "Width of the lens opening, mm")});
       });
  add(r, {"SetViewFocusDistance", {}, "Keep pictures sharp at a point, and let the rest blur", "Render", Persona::Model, {pt("What should be sharp"), num("Width of the lens opening in mm, 0 for none", "5")}, [](CommandContext& c) {
            const auto& v = c.a().view;
            if (!v.perspective) throw GeometryError("run it in a perspective view");
            auto s = lighting::settings(c.doc());
            const Vec3 look = v.screen.normal() * -1.0;
            s.focus = std::max(0.0, (c.point(0) - v.eye).dot(look)), s.aperture = std::max(0.0, c.number(1));
            if (!(s.focus > 0)) throw GeometryError("that point is behind the camera");
            lighting::setSettings(c.doc(), s);
            c.resultMessage = "Sharp " + say(s.focus, 1) + " " + unitName(c.doc().state().units) + " from the camera";
          }});
}

}  // namespace ak
