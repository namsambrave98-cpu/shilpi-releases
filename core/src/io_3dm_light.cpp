// Lights, the sun and the ground through .3dm: see io_3dm_light.hpp.
#include "io_3dm_light.hpp"

#if AKRITI_HAVE_3DM
#include <akriti/geometry.hpp>
#include <akriti/lighting.hpp>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace ak::light3dm {

namespace {
const wchar_t* kReach = L"Akriti light reach";
ON_3dPoint P(const Vec3& v) { return ON_3dPoint(v.x, v.y, v.z); }
ON_3dVector D(const Vec3& v) { return ON_3dVector(v.x, v.y, v.z); }
Vec3 V(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }
Vec3 V(const ON_3dVector& p) { return {p.x, p.y, p.z}; }
}  // namespace

ON_Light* write(const Object& o, ON_3dmObjectAttributes& a) {
  const auto s = lighting::read(o);
  if (!s) return nullptr;
  const auto& l = *o.light;
  auto* q = new ON_Light();
  using K = LightSource;
  q->SetStyle(l.kind == K::Point ? ON::world_point_light : l.kind == K::Spot ? ON::world_spot_light : l.kind == K::Directional ? ON::world_directional_light : l.kind == K::Linear ? ON::world_linear_light : ON::world_rectangular_light);
  q->SetLocation(P(s->at)), q->SetDirection(D(s->dir * s->length));
  if (l.kind == K::Linear) q->SetLocation(P(s->at - s->u)), q->SetLength(D(s->u * 2)), q->SetWidth(D((std::abs(s->u.x) > 1e-9 || std::abs(s->u.y) > 1e-9 ? Vec3{-s->u.y, s->u.x, 0} : Vec3{1, 0, 0}).normalized()));
  if (l.kind == K::Rectangular) q->SetLocation(P(s->at - s->u - s->v)), q->SetLength(D(s->u * 2)), q->SetWidth(D(s->v * 2));
  if (l.kind == K::Spot) q->SetSpotAngleRadians(std::acos(std::clamp(s->cosRim, -1.0, 1.0))), q->SetHotSpot(l.hardness / 100);
  q->SetDiffuse(ON_Color(l.color.r, l.color.g, l.color.b)), q->SetSpecular(ON_Color(l.color.r, l.color.g, l.color.b));
  q->SetIntensity(l.power / 100), q->SetShadowIntensity(l.shadow / 100), q->Enable(l.on);
  q->SetLightName(ON_wString(o.name.c_str()));
  ON_wString r;
  r.Format(L"%.17g", l.reach);
  a.SetUserString(kReach, r);
  return q;
}

bool read(const ON_Light& l, const ON_3dmObjectAttributes* a, double k, Object& o) {
  using K = LightSource;
  K q;
  if (l.IsPointLight()) q.kind = K::Point;
  else if (l.IsSpotLight()) q.kind = K::Spot;
  else if (l.IsDirectionalLight()) q.kind = K::Directional;
  else if (l.IsLinearLight()) q.kind = K::Linear;
  else if (l.IsRectangularLight()) q.kind = K::Rectangular;
  else return false;
  lighting::Shape s;
  s.at = V(l.Location()) * k;
  const Vec3 d = V(l.Direction()) * k, u = V(l.Length()) * k, v = V(l.Width()) * k;
  s.length = d.length();
  if (s.length > 1e-9) s.dir = d / s.length;
  else s.dir = {0, 0, -1}, s.length = 1000;
  if (q.kind == K::Linear || q.kind == K::Rectangular) {
    if (u.length() < 1e-9 || (q.kind == K::Rectangular && v.length() < 1e-9)) return false;
    s.u = u * 0.5, s.v = v * 0.5, s.at += s.u + (q.kind == K::Rectangular ? s.v : Vec3{});
  }
  if (q.kind == K::Spot) {
    const double angle = std::clamp(l.SpotAngleRadians(), 0.005, 1.55);
    s.cosRim = std::cos(angle);
    if (l.HotSpot() >= 0 && l.HotSpot() <= 1) q.hardness = l.HotSpot() * 100;
  }
  const ON_Color c = l.Diffuse();
  q.color = Color{std::uint8_t(c.Red()), std::uint8_t(c.Green()), std::uint8_t(c.Blue())};
  q.on = l.IsEnabled(), q.power = l.Intensity() * 100, q.shadow = std::clamp(l.ShadowIntensity(), 0.0, 1.0) * 100;
  // Files of other programs do not say how far a light carries: as far as what it points at.
  q.reach = q.kind == K::Spot ? s.length : std::max({s.length, u.length(), v.length(), 1000.0});
  ON_wString r;
  if (a && a->GetUserString(kReach, r))
    if (const double x = std::wcstod(r.Array(), nullptr); x > 0) q.reach = x * k;
  o = lighting::make(q.kind, s, std::clamp(q.reach * 0.03, 5.0, 100.0));
  o.light = q;
  return true;
}

void writeSettings(ONX_Model& m, const Document& doc) {
  const auto s = lighting::sun(doc);
  auto& q = m.m_settings.m_RenderSettings.Sun();
  q.SetEnableAllowed(true), q.SetManualControlAllowed(true);
  q.SetEnableOn(s.on), q.SetNorth(90 - s.north), q.SetIntensity(s.strength / 100);
  q.SetLatitude(s.latitude), q.SetLongitude(s.longitude), q.SetTimeZone(s.zone), q.SetLocalDateTime(s.year, s.month, s.day, s.hours);
  q.SetManualControlOn(s.byHand);
  if (s.byHand) q.SetAzimuth(s.azimuth), q.SetAltitude(s.altitude);
  const auto g = lighting::ground(doc);
  auto& p = m.m_settings.m_RenderSettings.GroundPlane();
  p.SetEnabled(g.on), p.SetAutoAltitude(g.automatic), p.SetAltitude(g.height), p.SetShadowOnly(g.shadowOnly);
}

void readSettings(const ONX_Model& m, Document& doc, double k, bool hasLights) {
  const auto& q = m.m_settings.m_RenderSettings.Sun();
  auto s = lighting::sun(doc);
  if (q.EnableOn()) {
    s.on = true, s.byHand = q.ManualControlOn(), s.north = std::remainder(90 - q.North(), 360.0), s.strength = std::max(0.0, q.Intensity() * 100);
    if (s.byHand) s.azimuth = q.Azimuth(), s.altitude = q.Altitude();
    s.latitude = q.Latitude(), s.longitude = q.Longitude(), s.zone = q.TimeZone() + (q.DaylightSavingOn() ? q.DaylightSavingMinutes() / 60.0 : 0);
    q.LocalDateTime(s.year, s.month, s.day, s.hours);
    lighting::setSun(doc, s);
  } else if (hasLights) {
    s.on = false;   // a room lit by its own lamps
    lighting::setSun(doc, s);
  }
  const auto& p = m.m_settings.m_RenderSettings.GroundPlane();
  if (p.Enabled()) {
    auto g = lighting::ground(doc);
    g.on = true, g.automatic = p.AutoAltitude(), g.height = p.Altitude() * k, g.shadowOnly = p.ShadowOnly();
    lighting::setGround(doc, g);
  }
}

}  // namespace ak::light3dm
#endif
