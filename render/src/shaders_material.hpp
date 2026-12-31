// WGSL for Rendered views: materials, textures, texture mapping and lighting.
// Appended to shaders::kViewport, whose Frame, Obj and isClipped it uses.
//
// Mappings are worked out per pixel from the object's own axes, so planar, box, cylinder
// and ball mappings need nothing stored per vertex, keep straight on coarse meshes, and
// follow the mapping handles at once.
#pragma once

namespace ak::render::shaders {

inline const char* kMaterial = R"WGSL(
struct Slot {
  a : vec4<f32>,   // first colour (linear), w: amount
  b : vec4<f32>,   // second colour (linear), w: bump height (mm)
  m : vec4<f32>,   // coordinates to repeats
  o : vec4<f32>,   // xy: offset, zw: one pixel
  i : vec4<i32>,   // on, kind (0 pattern, 1 picture, 2 normal map), projection (0 box, 1 flat, 2 channel), channel
  f : vec4<i32>,   // flags, layers
};
struct Material {
  base : vec4<f32>,  // linear colour, opacity
  p : vec4<f32>,     // metallic, roughness, reflectance, 1 = take the display colour
  c : vec4<f32>,     // clear coat, its roughness, sheen, unlit
  e : vec4<f32>,     // emission, w: how much of an overlay shows
  t : vec4<f32>,     // tint of reflections, tint of sheen, light inside, brushing
  u : vec4<f32>,     // colour inside, w: turn of the brushing
  k : vec4<i32>,     // side shown (0 both, 1 front, 2 back), 1 = drawn over another, side of a decal (1 facing, 2 away)
  s : array<Slot, 6>,
};
struct Axes { x : vec4<f32>, y : vec4<f32>, z : vec4<f32> };
struct Channel {
  x : vec4<f32>, y : vec4<f32>, z : vec4<f32>,
  s : vec4<f32>,
  i : vec4<i32>,     // type, channel, flags (1 capped, 2 divided, 4 uvw, 8 along the normal), stored set
  u : vec4<f32>, v : vec4<f32>,
};
struct Mapping {
  frame : array<Axes, 2>,
  ch : array<Channel, 8>,
};
@group(2) @binding(0) var<uniform> mtl : Material;
@group(2) @binding(1) var texSampler : sampler;
@group(2) @binding(2) var tex0 : texture_2d_array<f32>;
@group(2) @binding(3) var tex1 : texture_2d_array<f32>;
@group(2) @binding(4) var tex2 : texture_2d_array<f32>;
@group(2) @binding(5) var tex3 : texture_2d_array<f32>;
@group(2) @binding(6) var tex4 : texture_2d_array<f32>;
@group(2) @binding(7) var tex5 : texture_2d_array<f32>;
@group(3) @binding(0) var<uniform> map : Mapping;

struct RenderOut {
  @invariant @builtin(position) pos : vec4<f32>,
  @location(0) normal : vec3<f32>,
  @location(1) local : vec3<f32>,   // from the object's local origin (mm), turned as it is
  @location(2) rel : vec3<f32>,     // relative to the camera target
  @location(3) uv0 : vec4<f32>,     // the surface's own coordinates: 0..1, and mm
  @location(4) uv1 : vec4<f32>,     // two stored sets (custom, unwrapped)
};

@vertex fn vs_render(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32,
                     @location(3) uv0 : vec4<f32>, @location(4) uv1 : vec4<f32>) -> RenderOut {
  var o : RenderOut;
  let own = turned(obj.turn, p);
  let at = own + obj.offset.xyz;
  o.pos = frame.viewProj * vec4<f32>(at, 1.0);
  o.normal = turned(obj.turn, n);
  o.local = own;
  o.rel = at;
  o.uv0 = uv0;
  o.uv1 = uv1;
  return o;
}

const PI = 3.14159265;

// What is known about the pixel being drawn; the d values are changes to the next pixel across and down.
struct Here {
  p : vec3<f32>, px : vec3<f32>, py : vec3<f32>,
  n : vec3<f32>,
  uv0 : vec4<f32>, uv0x : vec4<f32>, uv0y : vec4<f32>,
  uv1 : vec4<f32>, uv1x : vec4<f32>, uv1y : vec4<f32>,
};
// Texture coordinates with their changes, and which of the image's layers to use.
struct Uv { t : vec2<f32>, x : vec2<f32>, y : vec2<f32>, layer : i32 };

fn turnOf(y : f32, x : f32) -> f32 {
  if (x == 0.0 && y == 0.0) { return 0.0; }
  let u = atan2(y, x) / (2.0 * PI);
  return select(u, u + 1.0, u < 0.0);
}

fn boxSide(r : vec3<f32>, n : vec3<f32>, capped : bool) -> i32 {
  let a = abs(n);
  var axis = select(1, 0, a.x >= a.y * 0.9999);
  if (capped && a.z > max(a.x, a.y) * 1.0001) { axis = 2; }
  var c = n.x;
  if (axis == 1) { c = n.y; } else if (axis == 2) { c = n.z; }
  return 2 * axis + select(2, 1, c < 0.0);
}
// The two coordinates across a side of a box.
fn onSide(side : i32, r : vec3<f32>) -> vec2<f32> {
  switch (side) {
    case 1: { return vec2<f32>(-r.y, r.z); }
    case 2: { return vec2<f32>(r.y, r.z); }
    case 3: { return vec2<f32>(r.x, r.z); }
    case 4: { return vec2<f32>(-r.x, r.z); }
    case 5: { return vec2<f32>(-r.x, r.y); }
    default: { return vec2<f32>(r.x, r.y); }
  }
}

fn channelIndex(number : i32) -> i32 {
  for (var k = 0; k < 8; k = k + 1) {
    if (map.ch[k].i.x != 0 && map.ch[k].i.y == number) { return k; }
  }
  return -1;
}
fn toUnit(k : i32, p : vec3<f32>) -> vec3<f32> {
  let q = vec4<f32>(p, 1.0);
  return vec3<f32>(dot(map.ch[k].x, q), dot(map.ch[k].y, q), dot(map.ch[k].z, q));
}
fn channelSide(k : i32, r : vec3<f32>, n : vec3<f32>) -> i32 {
  let t = map.ch[k].i.x;
  let capped = (map.ch[k].i.z & 1) != 0;
  if (t == 5) { return boxSide(r, n, capped); }
  if (t == 3 && capped) {
    let rad = length(r.xy);
    if (abs(r.z) > 1.0 + 1e-4) {
      if (abs(r.z) > rad) { return select(3, 2, r.z < 0.0); }
    } else if (rad <= 1.002 && abs(n.z) > abs(n.x) && abs(n.z) > abs(n.y)) {
      return select(3, 2, n.z < 0.0);
    }
  }
  return 1;
}
// How far along the normal a cylinder's or ball's surface is: the nearer of the two places. y: 0 if it never is.
fn along(a : f32, b : f32, c : f32) -> vec2<f32> {
  let d = b * b - 4.0 * a * c;
  if (abs(a) < 1e-9 || d < 0.0) { return vec2<f32>(0.0); }
  let q = sqrt(d);
  let t0 = (-b - q) / (2.0 * a);
  let t1 = (-b + q) / (2.0 * a);
  return vec2<f32>(select(t1, t0, abs(t0) <= abs(t1)), 1.0);
}
// A point under one of openNURBS's mappings (ON_TextureMapping), then the mapping's own offset, repeat and rotation.
fn channelUv(k : i32, side : i32, r0 : vec3<f32>, n : vec3<f32>) -> vec2<f32> {
  let t = map.ch[k].i.x;
  let flags = map.ch[k].i.z;
  let divided = (flags & 2) != 0;
  let capped = (flags & 1) != 0;
  let ray = (flags & 8) != 0;
  var r = r0;
  var T = vec3<f32>(0.0);
  if (t == 2) {
    if (ray && abs(n.z) > 1e-4) { r = r - n * (r.z / n.z); }
    T = vec3<f32>(0.5 * r.x + 0.5, 0.5 * r.y + 0.5, select(0.0, r.z, (flags & 4) != 0));
  } else if (t == 4) {
    if (ray) { let g = along(dot(n, n), 2.0 * dot(r, n), dot(r, r) - 1.0); r = r + n * g.x * g.y; }
    T = vec3<f32>(turnOf(r.y, r.x), atan2(r.z, length(r.xy)) / PI + 0.5, length(r));
  } else if (t == 3) {
    let rad = length(r.xy);
    if (side == 1) {
      if (ray) { let g = along(dot(n.xy, n.xy), 2.0 * dot(r.xy, n.xy), rad * rad - 1.0); r = r + n * g.x * g.y; }
      T = vec3<f32>(turnOf(r.y, r.x), 0.5 * r.z + 0.5, rad);
      if (divided) { T.x = T.x * 2.0 / 3.0; }
      if (capped) { T.y = clamp(T.y, 0.0, 1.0); }
    } else {
      if (side == 2) { r.x = -r.x; }
      if (rad > 1.0) { r = vec3<f32>(r.xy / rad, r.z); }
      T = vec3<f32>(0.5 * r.x + 0.5, 0.5 * r.y + 0.5, rad);
      if (divided) { T.x = (2.0 + f32(side) + T.x) / 6.0; }
    }
  } else if (t == 5) {
    if (ray) {
      let a = (side - 1) / 2;
      let wall = select(1.0, -1.0, (side & 1) == 1);
      if (abs(n[a]) > 1e-4) { r = r + n * ((wall - r[a]) / n[a]); }
    }
    let q = onSide(side, r) * 0.5 + 0.5;
    T = vec3<f32>(q, 0.0);
    if (divided) {
      var shift = array<f32, 7>(0.0, 3.0, 1.0, 0.0, 2.0, 4.0, 5.0);
      T.x = (shift[side] + T.x) / select(4.0, 6.0, capped);
    }
  }
  let q = vec4<f32>(T, 1.0);
  return vec2<f32>(dot(map.ch[k].u, q), dot(map.ch[k].v, q));
}
// Real length of one unit of u and v on a side, mm.
fn channelUnit(k : i32, side : i32) -> vec2<f32> {
  let s = abs(map.ch[k].s.xyz);
  let t = map.ch[k].i.x;
  let flags = map.ch[k].i.z;
  let divided = (flags & 2) != 0;
  if (t == 5) {
    var w = vec2<f32>(select(s.x, s.y, side <= 2), select(s.y, s.z, side <= 4));
    if (divided) { w.x = w.x * select(4.0, 6.0, (flags & 1) != 0); }
    return w;
  }
  if (t == 3) {
    if (side == 1) { return vec2<f32>(PI * 0.5 * (s.x + s.y) * select(1.0, 1.5, divided), s.z); }
    return vec2<f32>(s.x * select(1.0, 6.0, divided), s.y);
  }
  if (t == 4) { return vec2<f32>(PI * 0.5 * (s.x + s.y), PI * 0.5 * s.z); }
  if (t == 20) { return vec2<f32>(map.ch[k].s.w); }
  return s.xy;
}

fn finishUv(s : i32, t : vec2<f32>, x : vec2<f32>, y : vec2<f32>, layer : i32) -> Uv {
  let m = mtl.s[s].m;
  var o : Uv;
  o.t = vec2<f32>(dot(m.xy, t), dot(m.zw, t)) + mtl.s[s].o.xy;
  o.x = vec2<f32>(dot(m.xy, x), dot(m.zw, x));
  o.y = vec2<f32>(dot(m.xy, y), dot(m.zw, y));
  o.layer = layer;
  return o;
}

// Does this slot go by a mapping channel here? The box style does once the object has that channel.
fn viaChannel(s : i32) -> bool {
  let pr = mtl.s[s].i.z;
  return pr == 2 || (pr == 0 && channelIndex(mtl.s[s].i.w) >= 0);
}

// Texture coordinates of a slot. For the box style, `axis` says which pair of sides.
fn slotUv(s : i32, h : Here, axis : i32) -> Uv {
  let flags = mtl.s[s].f.x;
  if (viaChannel(s)) {
    let k = channelIndex(mtl.s[s].i.w);
    let real = (flags & 1) != 0;
    if (k < 0 || map.ch[k].i.x == 1) {
      // The surface's own coordinates.
      var t = h.uv0.xy;
      var x = h.uv0x.xy;
      var y = h.uv0y.xy;
      if (k >= 0) {
        let u = map.ch[k].u;
        let v = map.ch[k].v;
        t = vec2<f32>(dot(u.xy, t) + u.w, dot(v.xy, t) + v.w);
        x = vec2<f32>(dot(u.xy, x), dot(v.xy, x));
        y = vec2<f32>(dot(u.xy, y), dot(v.xy, y));
      }
      if (real) {
        // mm per unit differs from face to face: found from the two kept forms.
        let w = vec2<f32>(max(abs(h.uv0.z), abs(h.uv0x.z)) / max(max(abs(h.uv0.x), abs(h.uv0x.x)), 1e-9),
                          max(abs(h.uv0.w), abs(h.uv0y.w)) / max(max(abs(h.uv0.y), abs(h.uv0y.y)), 1e-9));
        t = t * w; x = x * w; y = y * w;
      }
      return finishUv(s, t, x, y, 0);
    }
    var unit = vec2<f32>(1.0);
    if (map.ch[k].i.x == 6 || map.ch[k].i.x == 20) {
      if (real) { unit = channelUnit(k, 1); }
      var t = h.uv1.xy; var x = h.uv1x.xy; var y = h.uv1y.xy;
      if (map.ch[k].i.w == 2) { t = h.uv1.zw; x = h.uv1x.zw; y = h.uv1y.zw; }
      let u = map.ch[k].u;
      let v = map.ch[k].v;
      return finishUv(s, vec2<f32>(dot(u.xy, t) + u.w, dot(v.xy, t) + v.w) * unit, vec2<f32>(dot(u.xy, x), dot(v.xy, x)) * unit,
                      vec2<f32>(dot(u.xy, y), dot(v.xy, y)) * unit, 0);
    }
    let r = toUnit(k, h.p);
    let sz = map.ch[k].s.xyz;
    let n = normalize(vec3<f32>(dot(map.ch[k].x.xyz, h.n), dot(map.ch[k].y.xyz, h.n), dot(map.ch[k].z.xyz, h.n)) * sz * sz);
    let side = channelSide(k, r, n);
    if (real) { unit = channelUnit(k, side); }
    let t = channelUv(k, side, r, n);
    var x = channelUv(k, side, toUnit(k, h.p + h.px), n) - t;
    var y = channelUv(k, side, toUnit(k, h.p + h.py), n) - t;
    let ty = map.ch[k].i.x;
    if (ty == 3 || ty == 4) {
      // The seam of a cylinder or a ball: one step there is not a whole turn.
      let whole = vec2<f32>(map.ch[k].u.x, map.ch[k].v.x) * select(1.0, 2.0 / 3.0, ty == 3 && (map.ch[k].i.z & 2) != 0);
      let l = max(dot(whole, whole), 1e-12);
      x = x - whole * round(dot(x, whole) / l);
      y = y - whole * round(dot(y, whole) / l);
    }
    return finishUv(s, t * unit, x * unit, y * unit, 0);
  }
  let g = select(0, 1, (flags & 2) != 0);
  let q = vec4<f32>(h.p, 1.0);
  let r = vec3<f32>(dot(map.frame[g].x, q), dot(map.frame[g].y, q), dot(map.frame[g].z, q));
  let rx = vec3<f32>(dot(map.frame[g].x.xyz, h.px), dot(map.frame[g].y.xyz, h.px), dot(map.frame[g].z.xyz, h.px));
  let ry = vec3<f32>(dot(map.frame[g].x.xyz, h.py), dot(map.frame[g].y.xyz, h.py), dot(map.frame[g].z.xyz, h.py));
  if (mtl.s[s].i.z == 1) { return finishUv(s, r.xy, rx.xy, ry.xy, 0); }
  let c = select(select(dot(map.frame[g].x.xyz, h.n), dot(map.frame[g].y.xyz, h.n), axis == 1), dot(map.frame[g].z.xyz, h.n), axis == 2);
  let side = 2 * axis + select(2, 1, c < 0.0);
  // Across the grain an end-grain picture shows, if there is one.
  let end = select(0, 1, g == 1 && axis == 0 && mtl.s[s].f.y > 1);
  return finishUv(s, onSide(side, r), onSide(side, rx), onSide(side, ry), end);
}

// How much each pair of sides counts for the box style. Flat parts take one; round parts blend
// softly between two where the texture has no edges that would show double.
fn sideWeights(s : i32, h : Here) -> vec3<f32> {
  if (mtl.s[s].i.z != 0 || viaChannel(s)) { return vec3<f32>(0.0, 0.0, 1.0); }
  let g = select(0, 1, (mtl.s[s].f.x & 2) != 0);
  let n = vec3<f32>(dot(map.frame[g].x.xyz, h.n), dot(map.frame[g].y.xyz, h.n), dot(map.frame[g].z.xyz, h.n));
  let side = boxSide(vec3<f32>(0.0), n, true);
  if ((mtl.s[s].f.x & 128) != 0) {
    return vec3<f32>(select(0.0, 1.0, side <= 2), select(0.0, 1.0, side == 3 || side == 4), select(0.0, 1.0, side >= 5));
  }
  var w = pow(abs(n), vec3<f32>(14.0));
  w = w / max(w.x + w.y + w.z, 1e-9);
  w = max(w - vec3<f32>(0.04), vec3<f32>(0.0));
  return w / (w.x + w.y + w.z);
}

fn texel(s : i32, t : vec2<f32>, l : i32, x : vec2<f32>, y : vec2<f32>) -> vec4<f32> {
  switch (s) {
    case 0: { return textureSampleGrad(tex0, texSampler, t, l, x, y); }
    case 1: { return textureSampleGrad(tex1, texSampler, t, l, x, y); }
    case 2: { return textureSampleGrad(tex2, texSampler, t, l, x, y); }
    case 3: { return textureSampleGrad(tex3, texSampler, t, l, x, y); }
    case 4: { return textureSampleGrad(tex4, texSampler, t, l, x, y); }
    default: { return textureSampleGrad(tex5, texSampler, t, l, x, y); }
  }
}
// The image at a place, with mirroring and one-time pictures; `inside` is 0 outside those.
fn look(s : i32, uv : Uv, t0 : vec2<f32>, inside : ptr<function, f32>) -> vec4<f32> {
  let flags = mtl.s[s].f.x;
  var t = t0;
  if ((flags & 16) != 0) {
    let q = t - 2.0 * floor(t * 0.5);
    t = select(q, 2.0 - q, q > vec2<f32>(1.0));
  }
  if ((flags & 32) != 0) {
    if (t.x < 0.0 || t.x > 1.0 || t.y < 0.0 || t.y > 1.0) { *inside = 0.0; }
    t = clamp(t, mtl.s[s].o.zw * 0.5, vec2<f32>(1.0) - mtl.s[s].o.zw * 0.5);
  }
  if ((flags & 256) != 0) { t = (floor(t / mtl.s[s].o.zw) + 0.5) * mtl.s[s].o.zw; }  // square pixels
  return texel(s, vec2<f32>(t.x, 1.0 - t.y), uv.layer, vec2<f32>(uv.x.x, -uv.x.y), vec2<f32>(uv.y.x, -uv.y.y));
}
fn lum(c : vec3<f32>) -> f32 { return dot(c, vec3<f32>(0.2126, 0.7152, 0.0722)); }

struct Sampled { c : vec3<f32>, alpha : f32, rough : f32, amount : f32 };
// A slot's colour (or grey value in c), for a pixel.
fn sampleSlot(s : i32, h : Here) -> Sampled {
  let flags = mtl.s[s].f.x;
  let w = sideWeights(s, h);
  var o : Sampled;
  o.amount = 0.0;
  for (var axis = 0; axis < 3; axis = axis + 1) {
    let k = w[axis];
    if (k <= 0.0) { continue; }
    let uv = slotUv(s, h, axis);
    var inside = 1.0;
    let v = look(s, uv, uv.t, &inside);
    if (mtl.s[s].i.y == 0) {
      let r = select(v.r, 1.0 - v.r, (flags & 4) != 0);
      o.c = o.c + k * mix(mtl.s[s].a.rgb, mtl.s[s].b.rgb, r) * (1.0 + 0.35 * (v.a * 2.0 - 1.0));
      o.rough = o.rough + k * (v.b - 0.502);
      o.alpha = o.alpha + k;
    } else {
      var c = v.rgb;
      if ((flags & 8) != 0) { c = vec3<f32>(lum(c)); }
      if ((flags & 4) != 0) { c = vec3<f32>(1.0) - c; }
      o.c = o.c + k * c;
      o.alpha = o.alpha + k * select(1.0, v.a, (flags & 64) != 0);
    }
    o.amount = o.amount + k * inside * mtl.s[s].a.w;
  }
  return o;
}

fn heightAt(s : i32, uv : Uv, t : vec2<f32>) -> f32 {
  var inside = 1.0;
  let v = look(s, uv, t, &inside);
  var r = select(lum(v.rgb), v.g, mtl.s[s].i.y == 0);
  if ((mtl.s[s].f.x & 4) != 0) { r = 1.0 - r; }
  return r * inside;
}
// Tilt the normal by the bump texture. Heights are in mm, so bumps are the size they say.
fn bump(h : Here, n : vec3<f32>) -> vec3<f32> {
  let s = 1;
  if (mtl.s[s].i.x == 0) { return n; }
  let w = sideWeights(s, h);
  let r1 = cross(h.py, n);
  let r2 = cross(n, h.px);
  let det = dot(h.px, r1);
  if (abs(det) < 1e-20) { return n; }
  var gx = 0.0;
  var gy = 0.0;
  var tilt = vec3<f32>(0.0);
  for (var axis = 0; axis < 3; axis = axis + 1) {
    if (w[axis] <= 0.0) { continue; }
    let uv = slotUv(s, h, axis);
    if (mtl.s[s].i.y == 2) {
      var inside = 1.0;
      let m = look(s, uv, uv.t, &inside).xyz * 2.0 - 1.0;
      // Where u and v grow on the surface.
      let T = r1 * uv.x.x + r2 * uv.y.x;
      let B = r1 * uv.x.y + r2 * uv.y.y;
      let sg = sign(det);
      tilt = tilt + w[axis] * inside * (normalize(T * sg + 1e-20) * m.x + normalize(B * sg + 1e-20) * m.y) / max(m.z, 0.1);
      continue;
    }
    // Steps of at least a pixel of the picture, or close-ups would show its squares.
    let texelSize = mtl.s[s].o.zw;
    let kx = max(1.0, 1.0 / max(max(abs(uv.x.x) / texelSize.x, abs(uv.x.y) / texelSize.y), 1e-6));
    let ky = max(1.0, 1.0 / max(max(abs(uv.y.x) / texelSize.x, abs(uv.y.y) / texelSize.y), 1e-6));
    gx = gx + w[axis] * (heightAt(s, uv, uv.t + uv.x * kx * 0.5) - heightAt(s, uv, uv.t - uv.x * kx * 0.5)) / kx;
    gy = gy + w[axis] * (heightAt(s, uv, uv.t + uv.y * ky * 0.5) - heightAt(s, uv, uv.t - uv.y * ky * 0.5)) / ky;
  }
  if (mtl.s[s].i.y == 2) { return normalize(n + tilt * mtl.s[s].a.w); }
  let k = mtl.s[s].b.w * mtl.s[s].a.w;
  let g = (r1 * gx + r2 * gy) * sign(det) * k;
  return normalize(n * abs(det) - g);
}

// ---- light ------------------------------------------------------------------------------------------
// A photographer's daylight: sky above, ground below, and two big soft windows for metal and glass to show.
fn skyColor(d : vec3<f32>) -> vec3<f32> {
  if (frame.around[0].w < 0.5) {
    let q = clamp(d.z, -1.0, 1.0);
    return select(mix(frame.around[1].rgb, frame.around[0].rgb, pow(-min(q, 0.0), 0.4)), mix(frame.around[1].rgb, frame.around[2].rgb, pow(max(q, 0.0), 0.6)), q >= 0.0);
  }
  let up = clamp(d.z, -1.0, 1.0);
  let horizon = vec3<f32>(0.86, 0.89, 0.93);
  let zenith = vec3<f32>(0.42, 0.58, 0.82);
  let ground = vec3<f32>(0.52, 0.51, 0.49);
  if (up >= 0.0) { return mix(horizon, zenith, pow(up, 0.6)); }
  return mix(horizon, ground, pow(-up, 0.4));
}
fn softbox(d : vec3<f32>, to : vec3<f32>, side : vec3<f32>, half : vec2<f32>, blur : f32) -> f32 {
  let k = dot(d, to);
  if (k <= 0.05) { return 0.0; }
  let up = cross(to, side);
  let q = abs(vec2<f32>(dot(d, side), dot(d, up)) / k);
  let e = 0.04 + blur * 1.2;
  let f = smoothstep(half + e, max(half - e, vec2<f32>(0.0)), q);
  // A wider, dimmer patch as the surface gets rougher.
  let area = (half.x * half.y) / ((half.x + blur) * (half.y + blur));
  return f.x * f.y * area;
}
fn environment(d : vec3<f32>, rough : f32) -> vec3<f32> {
  // The ground is darker right at the foot, so polished things have a horizon to show.
  var c = skyColor(d);
  if (frame.around[0].w < 0.5) { return mix(c, (frame.around[0].rgb + 2.0 * frame.around[1].rgb + frame.around[2].rgb) * 0.25, rough * rough); }
  let edge = 0.03 + rough * 0.5;
  c = c * mix(0.62, 1.0, smoothstep(-edge, edge, d.z));
  c = mix(c, vec3<f32>(0.66, 0.70, 0.75), rough * rough * 1.4);
  let a = softbox(d, normalize(vec3<f32>(-0.62, -0.62, 0.48)), normalize(vec3<f32>(0.62, -0.62, 0.0)), vec2<f32>(0.55, 0.38), rough);
  let b = softbox(d, normalize(vec3<f32>(0.80, -0.35, 0.35)), normalize(vec3<f32>(0.35, 0.80, 0.0)), vec2<f32>(0.22, 0.50), rough);
  let t = softbox(d, vec3<f32>(0.0, 0.0, 1.0), vec3<f32>(1.0, 0.0, 0.0), vec2<f32>(0.5, 0.5), rough);
  return (c + vec3<f32>(1.0, 0.98, 0.94) * (a * 1.5 + b * 0.9 + t * 0.5)) * frame.around[0].x;
}

// Colours stay as chosen up to a bright tone, and only highlights are bent towards white, as in
// Khronos's published PBR Neutral curve for showing products in their true colours.
fn toneMap(c : vec3<f32>) -> vec3<f32> {
  let start = 0.72;
  let peak = max(c.r, max(c.g, c.b));
  if (peak < start) { return max(c, vec3<f32>(0.0)); }
  let d = 1.0 - start;
  let top = 1.0 - d * d / (peak + d - start);
  let g = 1.0 - 1.0 / (0.15 * (peak - top) + 1.0);
  return mix(max(c, vec3<f32>(0.0)) * (top / peak), vec3<f32>(top), g);
}
fn toLinear(c : vec3<f32>) -> vec3<f32> { return pow(c, vec3<f32>(2.2)); }

fn ggx(nh : f32, a : f32) -> f32 {
  let a2 = a * a;
  let d = nh * nh * (a2 - 1.0) + 1.0;
  return a2 / (PI * d * d);
}
fn shadowGeom(nv : f32, nl : f32, rough : f32) -> f32 {
  let k = (rough + 1.0) * (rough + 1.0) / 8.0;
  return (nv / (nv * (1.0 - k) + k)) * (nl / (nl * (1.0 - k) + k));
}
// Brushed surfaces: the direction of the brushing, along the part's grain and turned as asked.
fn brushing(n : vec3<f32>) -> vec3<f32> {
  var x = map.frame[1].x.xyz - n * dot(map.frame[1].x.xyz, n);
  if (dot(x, x) < 1e-4) { x = map.frame[1].y.xyz - n * dot(map.frame[1].y.xyz, n); }
  x = normalize(x);
  let q = mtl.u.w * 2.0 * PI;
  return x * cos(q) + cross(n, x) * sin(q);
}
fn brushed(n : vec3<f32>, h : vec3<f32>, nh : f32, a : f32) -> f32 {
  if (mtl.t.w <= 0.0) { return ggx(nh, a); }
  let x = brushing(n);
  let s = sqrt(1.0 - 0.9 * mtl.t.w);
  let ax = max(a / s, 0.002);
  let ay = max(a * s, 0.002);
  let hx = dot(h, x) / ax;
  let hy = dot(h, cross(n, x)) / ay;
  let d = hx * hx + hy * hy + nh * nh;
  return 1.0 / (PI * ax * ay * d * d);
}
// Where a brushed surface looks for its reflection: the normal leans along the brushing.
fn bentFor(n : vec3<f32>, v : vec3<f32>, rough : f32) -> vec3<f32> {
  if (mtl.t.w <= 0.0) { return n; }
  let y = cross(n, brushing(n));
  let g = cross(cross(y, v), y);
  return normalize(mix(n, normalize(g + n * 1e-4), 0.7 * mtl.t.w * clamp(rough * 2.0, 0.0, 1.0)));
}
// Share of the surroundings a rough surface gives back (Karis's fit).
fn envShare(f0 : vec3<f32>, rough : f32, nv : f32) -> vec3<f32> {
  let r = rough * vec4<f32>(-1.0, -0.0275, -0.572, 0.022) + vec4<f32>(1.0, 0.0425, 1.04, -0.04);
  let a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
  let ab = vec2<f32>(-1.04, 1.04) * a004 + r.zw;
  return f0 * ab.x + ab.y;
}

@fragment fn fs_render(i : RenderOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
  var h : Here;
  h.p = i.local;
  h.px = dpdx(i.local);
  h.py = dpdy(i.local);
  h.uv0 = i.uv0; h.uv0x = dpdx(i.uv0); h.uv0y = dpdy(i.uv0);
  h.uv1 = i.uv1; h.uv1x = dpdx(i.uv1); h.uv1y = dpdy(i.uv1);
  h.n = normalize(i.normal);
  if (isClipped(i.rel)) { discard; }

  var v = -normalize(frame.viewDir.xyz);
  if (frame.eye.w > 0.5) { v = normalize(frame.eye.xyz - i.rel); }

  let shown = mtl.p.w > 0.5;   // no material: the display colour as a satin paint
  var base = select(mtl.base.rgb, toLinear(obj.color.rgb), shown);
  var opacity = mtl.base.w;
  var metal = mtl.p.x;
  var rough = select(mtl.p.y, obj.mat.y, shown);
  var glow = mtl.e.rgb;
  // Of a material made of two, or a picture stuck on: which side, and how much of it.
  if (mtl.k.x != 0 && (dot(h.n, v) >= 0.0) != (mtl.k.x == 1)) { discard; }
  let over = mtl.k.y != 0;
  var cover = select(1.0, mtl.e.w, over);
  if (mtl.k.z != 0) {
    var to = map.ch[0].z.xyz;
    if (map.ch[0].i.x != 2) {   // round ones face outwards
      let r = toUnit(0, h.p);
      to = map.ch[0].x.xyz * r.x + map.ch[0].y.xyz * r.y;
      if (map.ch[0].i.x == 4) { to = to + map.ch[0].z.xyz * r.z; }
    }
    if ((dot(h.n, to) > 0.0) != (mtl.k.z == 1)) { discard; }
  }
  // One loop, so that the long way to a texture is in the program once: Direct3D's translator takes
  // minutes over five copies of it.
  for (var s = 0; s < 6; s = s + 1) {
    if (s == 1 || mtl.s[s].i.x == 0) { continue; }
    let t = sampleSlot(s, h);
    if (s == 0) {
      base = mix(base, t.c, select(clamp(t.amount, 0.0, 1.0), 1.0, mtl.k.y == 2));
      if (mtl.k.y == 2) { cover = cover * t.alpha * clamp(t.amount, 0.0, 1.0); }
      else { opacity = opacity * mix(1.0, t.alpha, clamp(mtl.s[0].a.w, 0.0, 1.0)); }
      rough = rough + t.rough * t.amount;
    } else if (s == 2) { rough = mix(rough, lum(t.c), t.amount);
    } else if (s == 3) { metal = mix(metal, lum(t.c), t.amount);
    } else if (s == 4) {
      if (over) { cover = cover * mix(1.0, lum(t.c), t.amount); } else { opacity = opacity * mix(1.0, lum(t.c), t.amount); }
    } else { glow = mix(glow, t.c * max(1.0, lum(glow)), t.amount); }
  }
  if (opacity < 0.02 || cover < 0.004) { discard; }
  base = mix(base, mtl.u.rgb, mtl.t.z);   // light that comes out of the inside has the colour inside
  // Picked objects take the highlight colour.
  base = mix(base, toLinear(obj.color2.rgb), obj.color2.a);
  rough = clamp(rough, 0.03, 1.0);
  metal = clamp(metal, 0.0, 1.0);

  if (mtl.c.w > 0.5) {
    // Lit by nothing: exactly its own colour.
    return vec4<f32>(pow(clamp(base + glow, vec3<f32>(0.0), vec3<f32>(1.0)), vec3<f32>(1.0 / 2.2)) * opacity, opacity) * cover;
  }

  var gn = h.n;
  if (dot(gn, v) < 0.0) { gn = -gn; }
  var n = bump(h, gn);
  if (dot(n, v) < 0.02) { n = normalize(n + v * (0.02 - dot(n, v))); }

  // Lights: a warm sun high in the south-west, the surroundings, and a weak headlight so nothing goes black.
  let sunDir = frame.sun.xyz;
  let sunCol = frame.sunColor.rgb;
  let a = rough * rough;
  let f0 = mix(mtl.p.z * mix(vec3<f32>(1.0), base / max(lum(base), 1e-4), mtl.t.x), base, metal);
  let diffuseCol = base * (1.0 - metal);
  let hv = normalize(v + sunDir);
  let soft = 0.5 * mtl.t.z;                 // and reaches round past the edge of the light
  let nl = max(dot(n, sunDir), 0.0);
  let nd = max((dot(n, sunDir) + soft) / (1.0 + soft), 0.0);
  let nv = max(dot(n, v), 0.02);
  let nh = max(dot(n, hv), 0.0);
  let vh = max(dot(v, hv), 0.0);
  let F = f0 + (max(vec3<f32>(1.0 - rough), f0) - f0) * pow(1.0 - vh, 5.0);
  let specSun = brushed(n, hv, nh, max(a, 0.004)) * shadowGeom(nv, max(nl, 0.001), rough) * F / max(4.0 * nv * nl, 0.02);
  // Sun shadow: 3 x 3 filtered look-up, nudged along the normal against acne.
  var lit = 1.0;
  if (frame.shadow.x > 0.5 && obj.mat.x < 0.5) {
    let rel = i.rel + gn * frame.shadow.y * 1.5;
    let sc = frame.sunViewProj * vec4<f32>(rel, 1.0);
    let suv = vec2<f32>(sc.x * 0.5 + 0.5, 0.5 - sc.y * 0.5);
    if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0 && sc.z < 1.0) {
      let one = 1.0 / 2048.0;
      var sum = 0.0;
      for (var dx = -1; dx <= 1; dx = dx + 1) {
        for (var dy = -1; dy <= 1; dy = dy + 1) {
          sum = sum + textureSampleCompareLevel(shadowMap, shadowSampler, suv + vec2<f32>(f32(dx), f32(dy)) * one, sc.z - 0.0005);
        }
      }
      lit = sum / 9.0;
    }
    // The side turned from the sun is dark whatever the map says.
    lit = lit * smoothstep(-0.02 - soft, 0.05, dot(gn, sunDir));
  }
  var skyDiffuse = mix(skyColor(vec3<f32>(0.0, 0.0, -1.0)), skyColor(vec3<f32>(0.0, 0.0, 1.0)), n.z * 0.5 + 0.5);
  skyDiffuse = mix(vec3<f32>(lum(skyDiffuse)), skyDiffuse, 0.35);  // or white things would look blue
  if (frame.around[0].w > 0.5) { skyDiffuse = skyDiffuse * frame.around[0].x; }
  var diffuse = diffuseCol / PI * (vec3<f32>(1.0) - F) * sunCol * nd * lit;
  diffuse = diffuse + diffuseCol * skyDiffuse * (0.7 + 0.15 * lit) + diffuseCol * 0.08 * nv;
  let r = reflect(-v, bentFor(n, v, rough));
  var spec = min(specSun, vec3<f32>(12.0)) * sunCol * nl * lit;
  // The lights in the model, without shadows here.
  for (var k = 0; k < i32(frame.lampInfo.x); k = k + 1) {
    let l0 = frame.lamps[k * 4];
    let l1 = frame.lamps[k * 4 + 1];
    let l2 = frame.lamps[k * 4 + 2];
    let l3 = frame.lamps[k * 4 + 3];
    var to = -l1.xyz;
    var e = 1.0;
    if (l0.w != 2.0) {
      var at = l0.xyz;
      if (l0.w == 3.0) { at = at + l3.xyz * clamp(dot(i.rel - at, l3.xyz) / max(dot(l3.xyz, l3.xyz), 1e-6), -1.0, 1.0); }
      let d = at - i.rel;
      let d2 = max(dot(d, d), 1.0);
      to = d / sqrt(d2);
      e = 1.0 / d2;
      if (l0.w == 1.0) { e = e * smoothstep(l1.w, max(l3.w, l1.w + 1e-4), -dot(to, l1.xyz)); }
      if (l0.w == 4.0) { e = e * max(-dot(to, l1.xyz), 0.0); }
    }
    let ln = max(dot(n, to), 0.0) * e;
    let lh = normalize(v + to);
    let lf = f0 + (max(vec3<f32>(1.0 - rough), f0) - f0) * pow(1.0 - max(dot(v, lh), 0.0), 5.0);
    diffuse = diffuse + diffuseCol / PI * (vec3<f32>(1.0) - lf) * l2.rgb * ln;
    spec = spec + min(brushed(n, lh, max(dot(n, lh), 0.0), max(a, 0.004)) * shadowGeom(nv, max(dot(n, to), 0.001), rough) * lf / max(4.0 * nv * max(dot(n, to), 0.0), 0.02), vec3<f32>(12.0)) * l2.rgb * ln;
  }
  // What is reflected is not there to be scattered, and a matt surface hides part of it in its own
  // hollows: without this, matt colours come out hazy.
  let share = envShare(f0, rough, nv);
  spec = spec + environment(r, rough) * share * mix(1.0, 0.4, rough * rough);
  diffuse = diffuse * (vec3<f32>(1.0) - share);
  if (mtl.c.z > 0.0) {
    // Cloth: a soft glow where it turns away.
    diffuse = diffuse + mix(vec3<f32>(1.0), base, mtl.t.y) * mtl.c.z * 0.5 * pow(1.0 - nv, 3.0) * skyDiffuse;
  }
  if (mtl.c.x > 0.0) {
    // Lacquer on top, smooth whatever is under it.
    let gv = max(dot(gn, v), 0.02);
    let fc = (0.04 + 0.96 * pow(1.0 - gv, 5.0)) * mtl.c.x;
    let gl = max(dot(gn, sunDir), 0.0);
    let ca = max(mtl.c.y * mtl.c.y, 0.004);
    let cs = ggx(max(dot(gn, hv), 0.0), ca) * 0.25 * fc;
    diffuse = diffuse * (1.0 - fc);
    spec = spec * (1.0 - fc) + environment(reflect(-v, gn), mtl.c.y) * fc + min(cs, 12.0) * sunCol * gl * lit;
  }
  if (!front) { diffuse = diffuse * 0.85; }
  // See-through: what is reflected stays, the body thins out, and glass closes up at a slant.
  var alpha = opacity;
  if (opacity < 0.99) { alpha = mix(opacity, 1.0, 0.7 * pow(1.0 - nv, 4.0)); }
  let sum = diffuse * alpha + spec + glow;
  if (opacity < 0.99) {
    // The picture behind is in display colours, so the cover goes on after tone mapping.
    let shut = clamp(max(alpha, lum(sum)), 0.0, 1.0);
    return vec4<f32>(pow(toneMap(sum / shut * 1.4), vec3<f32>(1.0 / 2.2)) * shut, shut) * cover;
  }
  var shade = pow(toneMap(sum * 1.4), vec3<f32>(1.0 / 2.2));
  if (obj.mat.z > 0.0) {
    // The ground runs out into the sky instead of ending at an edge.
    if (obj.mat.w > 0.5) { shade = frame.sky.rgb * (0.6 + 0.4 * lit); }
    let d = length(i.local.xy - vec2<f32>(obj.mat.z)) / obj.mat.z;
    shade = mix(shade, frame.sky.rgb, smoothstep(0.35, 0.98, d));
  }
  // A breath of noise, so that wide soft shades have no bands.
  let q = fract(sin(dot(floor(i.pos.xy), vec2<f32>(12.9898, 78.233))) * 43758.5453);
  return vec4<f32>(shade + (q - 0.5) / 255.0, 1.0) * cover;
}
)WGSL";

}  // namespace ak::render::shaders
