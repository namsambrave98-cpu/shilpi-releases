// WGSL shaders for the viewport. One language, compiled by wgpu-native to
// DXIL/HLSL on Direct3D 12, MSL on Metal and SPIR-V on Vulkan.
#pragma once

namespace ak::render::shaders {

inline const char* kViewport = R"WGSL(
struct Frame {
  viewProj : mat4x4<f32>,
  viewDir  : vec4<f32>,   // xyz: direction the camera looks
  params   : vec4<f32>,   // x: xray alpha, y: 1 in Rendered mode
  camTarget : vec4<f32>,  // camera target (mm); world = local + offset + target
  sunViewProj : mat4x4<f32>,
  shadow    : vec4<f32>,  // x: on, y: shadow map texel (mm)
  clip      : array<vec4<f32>, 8>,  // clipping planes: xyz normal, w its offset from the camera target
  clipInfo  : vec4<f32>,  // x: how many clipping planes
  screen    : vec4<f32>,  // x, y: picture size in pixels, z: depth step that lifts wide lines off faces
  eye       : vec4<f32>,  // the eye, from the camera target; w: 1 in perspective
  sky       : vec4<f32>,  // Rendered: background (display colour)
  sun       : vec4<f32>,  // towards the sun
  sunColor  : vec4<f32>,  // black: no sun
  around    : array<vec4<f32>, 3>,   // light from below, from the side and from above; the first's w: 1 for the studio
  lamps     : array<vec4<f32>, 32>,  // eight lights: place and kind, direction and rim, colour, half length (line) and full
  lampInfo  : vec4<f32>,  // x: how many
  analysisA : vec4<f32>,  // surface analysis: xyz a direction, w zebra stripes
  analysisB : vec4<f32>,  // x, y: the draft angles (degrees)
  lines     : array<vec4<f32>, 8>,  // edges by what they are to their faces: colour (x below 0: the object's), w: width (px), 0 hidden
  outline   : vec4<f32>,  // where forms turn away: colour, w: width (px)
};
struct Obj {
  offset    : vec4<f32>,  // object local origin minus camera target (mm)
  color     : vec4<f32>,
  edgeColor : vec4<f32>,
  ids       : vec4<u32>,  // x: pick slot, y: cut faces: their own plane, z: a bit for each clipping plane that leaves it whole, w: 1 edge colours by kind, 2 edges shown and wide by kind
  color2    : vec4<f32>,  // Rendered: highlight colour of picked objects, w: how much
  mat       : vec4<f32>,  // Rendered: x 1 takes no shadows; without a material y roughness, z half the size of the ground (0 = not the ground)
  line      : vec4<f32>,  // edges: x width (px), y entries in the dash pattern, z model mm per pattern mm, w pattern length
  dash      : array<vec4<f32>, 2>,   // dash, gap, dash, gap ... (pattern mm)
  hatchU    : vec4<f32>,  // cut faces: x axis of the hatch and its start (mm, from the camera target)
  hatchV    : vec4<f32>,  // likewise y
  hatchInfo : vec4<f32>,  // x: lines, y: model mm per pattern mm, z: half a line's width (px), w: 1 = no fill behind
  hatch     : array<vec4<f32>, 12>,  // two per line: cos, sin, base x, base y; offset x, offset y, dash, gap
  turn      : vec4<f32>,  // how its shape is turned, as a quaternion (all 0: not), for shapes that several objects share
};
@group(0) @binding(0) var<uniform> frame : Frame;
@group(1) @binding(0) var<uniform> obj : Obj;
@group(0) @binding(1) var shadowMap : texture_depth_2d;
@group(0) @binding(2) var shadowSampler : sampler_comparison;

// A shape's own direction or place, turned as its object is.
fn turned(q : vec4<f32>, p : vec3<f32>) -> vec3<f32> { return p + 2.0 * cross(q.xyz, cross(q.xyz, p) + q.w * p); }
// Where a point of the shape is, from the camera target.
fn placed(p : vec3<f32>) -> vec3<f32> { return turned(obj.turn, p) + obj.offset.xyz; }

struct MeshOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) normal : vec3<f32>,
  @location(1) @interpolate(flat) face : u32,
  @location(2) world : vec3<f32>,
  @location(3) rel : vec3<f32>,   // position relative to the camera target, for clipping
};

// Is a point (relative to the camera target) on the cut-away side of a clipping plane?
fn isClipped(rel : vec3<f32>) -> bool {
  let n = u32(frame.clipInfo.x);
  for (var k = 0u; k < n; k = k + 1u) {
    if (k + 1u == obj.ids.y || (obj.ids.z & (1u << k)) != 0u) { continue; }   // a cut face lies on its own plane
    if (dot(frame.clip[k].xyz, rel) > frame.clip[k].w + 0.001) { return true; }
  }
  return false;
}

@vertex fn vs_mesh(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32) -> MeshOut {
  var o : MeshOut;
  let at = placed(p);
  o.pos = frame.viewProj * vec4<f32>(at, 1.0);
  o.normal = turned(obj.turn, n);
  o.face = face;
  o.world = at + frame.camTarget.xyz;
  o.rel = at;
  return o;
}

@vertex fn vs_shadow(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32) -> @builtin(position) vec4<f32> {
  return frame.sunViewProj * vec4<f32>(placed(p), 1.0);
}

@fragment fn fs_mesh(i : MeshOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
  return meshColor(i, front);
}

fn meshColor(i : MeshOut, front : bool) -> vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  if (frame.params.y > 1.5) { return obj.color; }   // hidden-line views: faces only cover what is behind
  // How fast the normal turns per mm across the screen: a curvature estimate (1 / radius) for analysis.
  let curv = max(length(dpdx(i.normal)) / max(length(dpdx(i.world)), 1e-6),
                 length(dpdy(i.normal)) / max(length(dpdy(i.world)), 1e-6));
  var n = normalize(i.normal);
  let v = -normalize(frame.viewDir.xyz);
  if (frame.params.z > 4.5 && frame.params.z < 5.5) { n = normalize(cross(dpdx(i.world), dpdy(i.world))); }  // flat facets
  let own = n;   // the face's own side, whichever way it is looked at
  if (dot(n, v) < 0.0) { n = -n; }
  // Headlight plus a soft key light from above, like a studio setup.
  let key = normalize(vec3<f32>(0.35, -0.45, 0.82));
  let diffuse = 0.55 * max(dot(n, v), 0.0) + 0.30 * max(dot(n, key), 0.0);
  let h = normalize(v + key);
  let spec = 0.18 * pow(max(dot(n, h), 0.0), 40.0);
  var c = obj.color.rgb * (0.28 + diffuse) + vec3<f32>(spec);
  if (!front) { c = c * 0.85; }
  // Surface analysis: zebra stripes (reflected bands show where surfaces meet smoothly)
  // and an environment map (a polished-chrome look that shows dents and kinks).
  let r = reflect(-v, n);
  if (frame.params.z > 0.5 && frame.params.z < 1.5) {
    let band = fract((asin(clamp(dot(r, frame.analysisA.xyz), -1.0, 1.0)) / 3.14159 + 0.5) * frame.analysisA.w);
    let s = smoothstep(0.46, 0.5, band) - smoothstep(0.96, 1.0, band);
    c = mix(vec3<f32>(0.05), vec3<f32>(0.97), s);
  } else if (frame.params.z > 5.5) {
    c = vec3<f32>(clamp(0.55 + dot(i.rel, v) * frame.params.w, 0.04, 1.0));   // depth: near is light
  } else if (frame.params.z > 4.5) {
  } else if (frame.params.z > 3.5) {
    // Curvature: blue where flat, through green and yellow, to red at the radius given (params.w is 1 / radius).
    let t = clamp(curv / max(frame.params.w, 1e-9), 0.0, 1.0);
    var k = mix(vec3<f32>(0.15, 0.3, 0.9), vec3<f32>(0.1, 0.8, 0.3), clamp(t * 3.0, 0.0, 1.0));
    k = mix(k, vec3<f32>(0.95, 0.85, 0.1), clamp(t * 3.0 - 1.0, 0.0, 1.0));
    k = mix(k, vec3<f32>(0.9, 0.15, 0.1), clamp(t * 3.0 - 2.0, 0.0, 1.0));
    c = k * (0.65 + 0.35 * max(dot(n, v), 0.0));
  } else if (frame.params.z > 2.5) {
    // Draft angle to the pull direction: green where the face draws from the mould (above the higher angle),
    // red undercut (below the lower one), blue between.
    let ang = degrees(asin(clamp(dot(own, frame.analysisA.xyz), -1.0, 1.0)));
    if (ang > frame.analysisB.y) { c = mix(vec3<f32>(0.3, 0.8, 0.3), vec3<f32>(0.1, 0.5, 0.1), clamp(ang / 90.0, 0.0, 1.0)); }
    else if (ang >= frame.analysisB.x) { c = vec3<f32>(0.25, 0.45, 0.9); }
    else { c = vec3<f32>(0.85, 0.2, 0.2); }
    c = c * (0.6 + 0.4 * max(dot(n, v), 0.0));
  } else if (frame.params.z > 1.5) {
    let up = r.z;
    var e = mix(vec3<f32>(0.85, 0.88, 0.92), vec3<f32>(0.25, 0.42, 0.75), clamp(up, 0.0, 1.0));
    if (up < 0.0) { e = mix(vec3<f32>(0.42, 0.36, 0.30), vec3<f32>(0.10, 0.09, 0.08), clamp(-up * 3.0, 0.0, 1.0)); }
    c = e * (0.85 + 0.15 * max(dot(n, v), 0.0));
  }
  return vec4<f32>(c, obj.color.a);
}

// Rendered mode is in shaders_material.hpp.

// An edge's number has what it is in its top four bits (LineKind). Its colour, and its width in w: 0 when it is not shown.
fn edgeLook(edge : u32, how : u32, own : vec4<f32>, width : f32) -> vec4<f32> {
  let k = frame.lines[(edge >> 28u) & 7u];
  if ((edge >> 28u) == 7u && frame.clipInfo.y > 0.5) { return vec4<f32>(0.0); }   // isocurves hidden
  if ((how & 2u) == 0u) { return vec4<f32>(own.rgb, width); }
  if ((how & 1u) == 0u || k.x < 0.0) { return vec4<f32>(own.rgb, k.w); }
  return k;
}
const kNowhere = vec4<f32>(2.0, 2.0, 2.0, 1.0);

// The far sides of a form, moved outwards along the screen, so that a rim of them shows where it turns away.
struct OutlineOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) rel : vec3<f32>,
  @location(1) normal : vec3<f32>,
};
@vertex fn vs_outline(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32) -> OutlineOut {
  var o : OutlineOut;
  let at = placed(p);
  let side = turned(obj.turn, n);
  var c = frame.viewProj * vec4<f32>(at, 1.0);
  let d = frame.viewProj * vec4<f32>(side, 0.0);
  let along = (d.xy * c.w - c.xy * d.w) * frame.screen.xy;
  let l = length(along);
  if (l > 1e-12) { c = vec4<f32>(c.xy + along / l * frame.outline.w / (frame.screen.xy * 0.5) * c.w, c.zw); }
  o.pos = c;
  o.rel = at;
  o.normal = side;
  return o;
}
@fragment fn fs_outline(i : OutlineOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  var v = -normalize(frame.viewDir.xyz);
  if (frame.eye.w > 0.5) { v = normalize(frame.eye.xyz - i.rel); }
  if (abs(dot(normalize(i.normal), v)) > 0.6) { discard; }   // the back of an open surface is no rim
  return vec4<f32>(frame.outline.rgb, 1.0);
}

struct LineOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) @interpolate(flat) edge : u32,
  @location(1) rel : vec3<f32>,
};

@vertex fn vs_edge(@location(0) p : vec3<f32>, @location(1) edge : u32) -> LineOut {
  var o : LineOut;
  let at = placed(p);
  o.pos = frame.viewProj * vec4<f32>(at, 1.0);
  if (edgeLook(edge, obj.ids.w, obj.edgeColor, 1.0).w <= 0.0) { o.pos = kNowhere; }
  o.edge = edge;
  o.rel = at;
  return o;
}

@fragment fn fs_edge(i : LineOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  return vec4<f32>(edgeLook(i.edge, obj.ids.w, obj.edgeColor, 1.0).rgb, obj.edgeColor.a);
}

// A cut face: its fill, then the hatch lines worked out per pixel so they stay sharp at any zoom.
@fragment fn fs_cap(i : MeshOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  let uv = vec2<f32>(dot(i.rel, obj.hatchU.xyz) - obj.hatchU.w, dot(i.rel, obj.hatchV.xyz) - obj.hatchV.w);
  let mmpx = max(max(length(dpdx(uv)), length(dpdy(uv))), 1e-9);
  let scale = max(obj.hatchInfo.y, 1e-9);
  let pxPer = scale / mmpx;     // pixels for one mm of pattern
  let p = uv / scale;
  let half = max(obj.hatchInfo.z, 0.5);
  var ink = 0.0;
  let n = u32(obj.hatchInfo.x);
  for (var k = 0u; k < n; k = k + 1u) {
    let a = obj.hatch[2u * k];
    let b = obj.hatch[2u * k + 1u];
    let q = p - a.zw;
    let x = q.x * a.x + q.y * a.y;
    let y = -q.x * a.y + q.y * a.x;
    let row = round(y / b.y);
    let d = abs(y - row * b.y) * pxPer;
    var cover = clamp(half + 0.5 - d, 0.0, 1.0);
    let gapPx = abs(b.y) * pxPer;
    // Lines closer than the screen can show blend into an even tone.
    cover = mix(clamp(2.0 * half / max(gapPx, 1e-6), 0.0, 0.45), cover, clamp((gapPx - 2.0) / 2.0, 0.0, 1.0));
    let period = b.z + b.w;
    if (b.w > 0.0) {
      let t = fract((x - row * b.x) / period) * period;
      if (t > b.z) { cover = 0.0; }
    }
    ink = max(ink, cover);
  }
  if (obj.hatchInfo.w > 0.5) {
    if (ink < 0.02) { discard; }
    return vec4<f32>(obj.color2.rgb, ink);
  }
  return vec4<f32>(mix(obj.color.rgb, obj.color2.rgb, ink), 1.0);
}

struct WideOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) @interpolate(flat) edge : u32,
  @location(1) rel : vec3<f32>,
  @location(2) along : f32,
};

// One edge segment as two triangles, `line.x` pixels wide.
@vertex fn vs_wide(@builtin(vertex_index) vi : u32, @location(0) a : vec3<f32>, @location(1) ea : u32,
                   @location(2) b : vec3<f32>, @location(3) len : vec2<f32>) -> WideOut {
  var ra = placed(a);
  var rb = placed(b);
  var pa = frame.viewProj * vec4<f32>(ra, 1.0);
  var pb = frame.viewProj * vec4<f32>(rb, 1.0);
  var la = len.x;
  var lb = len.y;
  // Keep both ends in front of the eye.
  let eps = 1e-4;
  if (pa.w < eps && pb.w >= eps) {
    let t = (eps - pa.w) / (pb.w - pa.w);
    pa = mix(pa, pb, t); ra = mix(ra, rb, t); la = mix(la, lb, t);
  } else if (pb.w < eps && pa.w >= eps) {
    let t = (eps - pb.w) / (pa.w - pb.w);
    pb = mix(pb, pa, t); rb = mix(rb, ra, t); lb = mix(lb, la, t);
  }
  let width = edgeLook(ea, obj.ids.w, obj.edgeColor, obj.line.x).w;
  let half = max(width, 1.0) * 0.5;
  let sa = pa.xy / max(pa.w, eps) * frame.screen.xy * 0.5;
  let sb = pb.xy / max(pb.w, eps) * frame.screen.xy * 0.5;
  var dir = sb - sa;
  let l = length(dir);
  if (l > 1e-6) { dir = dir / l; } else { dir = vec2<f32>(1.0, 0.0); }
  let nrm = vec2<f32>(-dir.y, dir.x);
  let atB = vi == 1u || vi == 2u || vi == 4u;
  let up = vi == 2u || vi == 4u || vi == 5u;
  var o : WideOut;
  var p = select(pa, pb, atB);
  // Square ends reach half a width further, so corners of thick lines close up.
  var ext = 0.0;
  if (obj.line.y < 0.5 && width > 1.5) { ext = half; }
  let off = dir * select(-ext, ext, atB) + nrm * select(-half, half, up);
  p = vec4<f32>(p.xy + off / (frame.screen.xy * 0.5) * p.w, p.z + frame.screen.z * p.w, p.w);
  o.pos = p;
  o.edge = ea;
  o.rel = select(ra, rb, atB);
  o.along = select(la, lb, atB);
  if (width <= 0.0 || (pa.w < eps && pb.w < eps)) { o.pos = vec4<f32>(2.0, 2.0, 0.0, 1.0); }
  return o;
}

fn dashEntry(k : u32) -> f32 { return obj.dash[k / 4u][k % 4u]; }

@fragment fn fs_wide(i : WideOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  let color = vec4<f32>(edgeLook(i.edge, obj.ids.w, obj.edgeColor, obj.line.x).rgb, obj.edgeColor.a);
  let n = u32(obj.line.y);
  if (n > 1u) {
    let mm = i.along / max(obj.line.z, 1e-9);
    let step = max(abs(dpdx(mm)) + abs(dpdy(mm)), 1e-9);   // pattern mm per pixel
    // Patterns too fine to show are drawn as a solid, lighter line.
    if (obj.line.w / step < 4.0) { return vec4<f32>(color.rgb, 0.55); }
    let t = fract(mm / obj.line.w) * obj.line.w;
    var at = 0.0;
    var on = false;
    for (var k = 0u; k < n; k = k + 1u) {
      let e = dashEntry(k);
      if (k % 2u == 0u) {
        let dot = max(e, max(obj.line.x, 1.5) * step);   // a dot is as long as the line is wide
        if (t >= at && t < at + dot) { on = true; }
      }
      at = at + e;
    }
    if (!on) { discard; }
  }
  return color;
}

// Edges behind faces: always short dashes, about 7 pixels on and 4 off, whatever the linetype.
@fragment fn fs_wide_hidden(i : WideOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  let step = max(length(vec2<f32>(dpdx(i.along), dpdy(i.along))), 1e-9);   // model mm per pixel
  let whole = exp2(round(log2(step)));                                      // steady while the view moves
  if (fract(i.along / (whole * 11.0)) > 0.62) { discard; }
  return vec4<f32>(obj.edgeColor.rgb, obj.edgeColor.a * 0.75);
}

@fragment fn fs_mesh_pick(i : MeshOut) -> @location(0) vec2<u32> {
  if (isClipped(i.rel)) { discard; }
  return vec2<u32>(obj.ids.x, i.face);
}

@fragment fn fs_edge_pick(i : LineOut) -> @location(0) vec2<u32> {
  if (isClipped(i.rel)) { discard; }
  return vec2<u32>(obj.ids.x, (i.edge & 0x0fffffffu) | 0x80000000u);
}

struct OverlayOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) color : vec4<f32>,
};

@vertex fn vs_overlay(@location(0) p : vec3<f32>, @location(1) c : vec4<f32>) -> OverlayOut {
  var o : OverlayOut;
  o.pos = frame.viewProj * vec4<f32>(p, 1.0);
  o.color = c;
  return o;
}

@fragment fn fs_overlay(i : OverlayOut) -> @location(0) vec4<f32> {
  return i.color;
}
)WGSL";

// Whole pictures: many of one still view, added up and evened out.
inline const char* kPicture = R"WGSL(
@group(0) @binding(0) var picture : texture_2d<f32>;
@vertex fn vs_picture(@builtin(vertex_index) i : u32) -> @builtin(position) vec4<f32> {
  return vec4<f32>(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0.0, 1.0);
}
@fragment fn fs_add(@builtin(position) p : vec4<f32>) -> @location(0) vec4<f32> {
  return textureLoad(picture, vec2<i32>(p.xy), 0);
}
@fragment fn fs_mean(@builtin(position) p : vec4<f32>) -> @location(0) vec4<f32> {
  let s = textureLoad(picture, vec2<i32>(p.xy), 0);
  return vec4<f32>(s.rgb / max(s.a, 1e-4), 1.0);
}
)WGSL";

// Many small objects in one draw. Their shapes lie one after another in shared buffers, each vertex with
// the seat of its object; the seat gives the row of what the object looks like in this view. A shape that
// several objects share is there once and drawn once for each: then the seats come by the object.
inline const char* kOneObject = "@group(1) @binding(0) var<uniform> obj : Obj;";
inline const char* kManyObjects = R"WGSL(
struct Row { offset : vec4<f32>, color : vec4<f32>, edgeColor : vec4<f32>, ids : vec4<u32>, turn : vec4<f32> };
@group(1) @binding(0) var<storage, read> rows : array<Row>;
@group(1) @binding(1) var<storage, read> seats : array<u32>;   // row; top bit: no faces here, next: no edges
var<private> obj : Obj;
fn take(row : u32) {
  obj.offset = rows[row].offset;
  obj.color = rows[row].color;
  obj.edgeColor = rows[row].edgeColor;
  obj.ids = rows[row].ids;
}
)WGSL";
inline const char* kMany = R"WGSL(
struct ManyOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) normal : vec3<f32>,
  @location(1) @interpolate(flat) face : u32,
  @location(2) world : vec3<f32>,
  @location(3) rel : vec3<f32>,
  @location(4) @interpolate(flat) row : u32,
};
@vertex fn vs_many(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32, @location(3) seat : u32) -> ManyOut {
  var o : ManyOut;
  let s = seats[seat];
  if ((s & 0x80000000u) != 0u) { o.pos = vec4<f32>(2.0, 2.0, 2.0, 1.0); return o; }   // outside the picture
  o.row = s & 0x3fffffffu;
  let at = turned(rows[o.row].turn, p) + rows[o.row].offset.xyz;
  o.pos = frame.viewProj * vec4<f32>(at, 1.0);
  o.normal = turned(rows[o.row].turn, n);
  o.face = face;
  o.world = at + frame.camTarget.xyz;
  o.rel = at;
  return o;
}
@fragment fn fs_many(i : ManyOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
  take(i.row);
  return meshColor(MeshOut(i.pos, i.normal, i.face, i.world, i.rel), front);
}
@fragment fn fs_many_pick(i : ManyOut) -> @location(0) vec2<u32> {
  take(i.row);
  if (isClipped(i.rel)) { discard; }
  return vec2<u32>(obj.ids.x, i.face);
}

struct ManyLine {
  @builtin(position) pos : vec4<f32>,
  @location(0) @interpolate(flat) edge : u32,
  @location(1) rel : vec3<f32>,
  @location(2) @interpolate(flat) row : u32,
};
@vertex fn vs_many_edges(@location(0) p : vec3<f32>, @location(1) edge : u32, @location(2) seat : u32) -> ManyLine {
  var o : ManyLine;
  let s = seats[seat];
  if ((s & 0x40000000u) != 0u) { o.pos = vec4<f32>(2.0, 2.0, 2.0, 1.0); return o; }
  o.row = s & 0x3fffffffu;
  o.rel = turned(rows[o.row].turn, p) + rows[o.row].offset.xyz;
  o.pos = frame.viewProj * vec4<f32>(o.rel, 1.0);
  if (edgeLook(edge, rows[o.row].ids.w, rows[o.row].edgeColor, 1.0).w <= 0.0) { o.pos = kNowhere; }
  o.edge = edge;
  return o;
}
@fragment fn fs_many_edges(i : ManyLine) -> @location(0) vec4<f32> {
  take(i.row);
  if (isClipped(i.rel)) { discard; }
  return vec4<f32>(edgeLook(i.edge, obj.ids.w, obj.edgeColor, 1.0).rgb, obj.edgeColor.a);
}
@fragment fn fs_many_edges_pick(i : ManyLine) -> @location(0) vec2<u32> {
  take(i.row);
  if (isClipped(i.rel)) { discard; }
  return vec2<u32>(obj.ids.x, (i.edge & 0x0fffffffu) | 0x80000000u);
}
)WGSL";

}  // namespace ak::render::shaders
