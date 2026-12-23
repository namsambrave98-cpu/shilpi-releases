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
};
struct Obj {
  offset    : vec4<f32>,  // object local origin minus camera target (mm)
  color     : vec4<f32>,
  edgeColor : vec4<f32>,
  ids       : vec4<u32>,  // x: pick slot, y: cut faces: their own plane, z: a bit for each clipping plane that leaves it whole
  color2    : vec4<f32>,  // Rendered: pattern colour
  mat       : vec4<f32>,  // Rendered: metallic, roughness, pattern, pattern size (mm)
  tex       : vec4<f32>,  // Rendered: x 1 with an image texture, y its repeat (mm)
  line      : vec4<f32>,  // edges: x width (px), y entries in the dash pattern, z model mm per pattern mm, w pattern length
  dash      : array<vec4<f32>, 2>,   // dash, gap, dash, gap ... (pattern mm)
  hatchU    : vec4<f32>,  // cut faces: x axis of the hatch and its start (mm, from the camera target)
  hatchV    : vec4<f32>,  // likewise y
  hatchInfo : vec4<f32>,  // x: lines, y: model mm per pattern mm, z: half a line's width (px), w: 1 = no fill behind
  hatch     : array<vec4<f32>, 12>,  // two per line: cos, sin, base x, base y; offset x, offset y, dash, gap
};
@group(0) @binding(0) var<uniform> frame : Frame;
@group(1) @binding(0) var<uniform> obj : Obj;
@group(0) @binding(1) var shadowMap : texture_depth_2d;
@group(0) @binding(2) var shadowSampler : sampler_comparison;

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
  o.pos = frame.viewProj * vec4<f32>(p + obj.offset.xyz, 1.0);
  o.normal = n;
  o.face = face;
  o.world = p + obj.offset.xyz + frame.camTarget.xyz;
  o.rel = p + obj.offset.xyz;
  return o;
}

@vertex fn vs_shadow(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32) -> @builtin(position) vec4<f32> {
  return frame.sunViewProj * vec4<f32>(p + obj.offset.xyz, 1.0);
}

@fragment fn fs_mesh(i : MeshOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  if (frame.params.y > 1.5) { return obj.color; }   // hidden-line views: faces only cover what is behind
  // How fast the normal turns per mm across the screen: a curvature estimate (1 / radius) for analysis.
  let curv = max(length(dpdx(i.normal)) / max(length(dpdx(i.world)), 1e-6),
                 length(dpdy(i.normal)) / max(length(dpdy(i.world)), 1e-6));
  var n = normalize(i.normal);
  let v = -normalize(frame.viewDir.xyz);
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
    let band = fract((asin(clamp(r.z, -1.0, 1.0)) / 3.14159 + 0.5) * 14.0);
    let s = smoothstep(0.46, 0.5, band) - smoothstep(0.96, 1.0, band);
    c = mix(vec3<f32>(0.05), vec3<f32>(0.97), s);
  } else if (frame.params.z > 3.5) {
    // Curvature: blue where flat, through green and yellow, to red at the radius given (params.w is 1 / radius).
    let t = clamp(curv / max(frame.params.w, 1e-9), 0.0, 1.0);
    var k = mix(vec3<f32>(0.15, 0.3, 0.9), vec3<f32>(0.1, 0.8, 0.3), clamp(t * 3.0, 0.0, 1.0));
    k = mix(k, vec3<f32>(0.95, 0.85, 0.1), clamp(t * 3.0 - 1.0, 0.0, 1.0));
    k = mix(k, vec3<f32>(0.9, 0.15, 0.1), clamp(t * 3.0 - 2.0, 0.0, 1.0));
    c = k * (0.65 + 0.35 * max(dot(n, v), 0.0));
  } else if (frame.params.z > 2.5) {
    // Draft angle to world Z: green where the face draws from the mould (> 3 degrees), red undercut, blue vertical.
    let ang = degrees(asin(clamp(n.z, -1.0, 1.0)));
    if (ang > 3.0) { c = mix(vec3<f32>(0.3, 0.8, 0.3), vec3<f32>(0.1, 0.5, 0.1), clamp(ang / 90.0, 0.0, 1.0)); }
    else if (ang > -3.0) { c = vec3<f32>(0.25, 0.45, 0.9); }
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

// ---------------------------------------------------------------- Rendered mode
// Procedural textures (world-fixed, projected from three sides so no UVs are needed),
// physically based shading with a sun, a sky and sky reflections, then filmic tone mapping.
fn hash3(p : vec3<f32>) -> f32 {
  let q = fract(p * 0.1031);
  let r = q + dot(q, q.yzx + 33.33);
  return fract((r.x + r.y) * r.z);
}
fn vnoise(p : vec3<f32>) -> f32 {
  let i = floor(p);
  let f = fract(p);
  let u = f * f * (3.0 - 2.0 * f);
  let a = mix(mix(hash3(i), hash3(i + vec3<f32>(1.0, 0.0, 0.0)), u.x),
              mix(hash3(i + vec3<f32>(0.0, 1.0, 0.0)), hash3(i + vec3<f32>(1.0, 1.0, 0.0)), u.x), u.y);
  let b = mix(mix(hash3(i + vec3<f32>(0.0, 0.0, 1.0)), hash3(i + vec3<f32>(1.0, 0.0, 1.0)), u.x),
              mix(hash3(i + vec3<f32>(0.0, 1.0, 1.0)), hash3(i + vec3<f32>(1.0, 1.0, 1.0)), u.x), u.y);
  return mix(a, b, u.z);
}
fn fbm(p : vec3<f32>) -> f32 {
  var v = 0.0;
  var a = 0.5;
  var q = p;
  for (var k = 0; k < 4; k = k + 1) {
    v = v + a * vnoise(q);
    q = q * 2.03 + vec3<f32>(1.7, 9.2, 3.1);
    a = a * 0.5;
  }
  return v;
}

// Pattern value 0..1 (0 = base colour, 1 = pattern colour) on a 2D plane, coordinates in pattern units.
// z is the third coordinate, for wood rings.
fn pattern2(kind : i32, uv : vec2<f32>, z : f32) -> vec2<f32> {   // x: mix amount, y: roughness change
  if (kind == 1) {  // wood: rings around the board's long axis (u), stretched along it
    let r = length(vec2<f32>(uv.y, z * 0.7)) * 3.0 + fbm(vec3<f32>(uv.x * 0.25, uv.y * 1.5, z * 1.5)) * 2.0;
    let ring = smoothstep(0.55, 0.95, fract(r)) * 0.8;
    let streak = fbm(vec3<f32>(uv.x * 0.15, uv.y * 12.0, z * 12.0));
    return vec2<f32>(clamp(ring + (streak - 0.5) * 0.35 + 0.05, 0.0, 1.0), ring * 0.08);
  }
  if (kind == 2) {  // marble: thin turbulent veins
    let t = uv.x * 2.0 + uv.y + fbm(vec3<f32>(uv * 3.0, z * 3.0)) * 4.0;
    let vein = pow(1.0 - abs(sin(t * 3.14159)), 18.0);
    return vec2<f32>(clamp(vein + fbm(vec3<f32>(uv * 9.0, z)) * 0.15, 0.0, 1.0), -0.05);
  }
  if (kind == 3) {  // brick 230 x 75 with 10 mm joints, half-bond
    let b = vec2<f32>(uv.x, uv.y * (230.0 / 85.0));
    let row = floor(b.y);
    let x = b.x + 0.5 * (row - 2.0 * floor(row / 2.0));
    let f = vec2<f32>(fract(x), fract(b.y));
    let jx = 10.0 / 240.0;
    let jy = 10.0 / 85.0;
    let mortar = select(0.0, 1.0, f.x < jx || f.y < jy);
    let tint = (hash3(vec3<f32>(floor(x), row, 3.0)) - 0.5) * 0.25 + fbm(vec3<f32>(uv * 20.0, z)) * 0.2;
    return vec2<f32>(mortar, 0.0) + vec2<f32>(0.0, tint);
  }
  if (kind == 4) {  // concrete or plaster: soft blotches and pores
    let n = fbm(vec3<f32>(uv * 4.0, z * 4.0));
    let pores = select(0.0, 0.6, vnoise(vec3<f32>(uv * 60.0, z * 60.0)) > 0.86);
    return vec2<f32>(clamp(n * 0.9 - 0.25 + pores, 0.0, 1.0), 0.0);
  }
  if (kind == 5) {  // tiles with 3 mm joints
    let f = fract(uv);
    let j = 3.0 / 300.0;
    let joint = select(0.0, 1.0, f.x < j || f.y < j);
    return vec2<f32>(joint, joint * 0.5);
  }
  if (kind == 6) {  // checker
    let c = floor(uv.x) + floor(uv.y);
    return vec2<f32>(c - 2.0 * floor(c / 2.0), 0.0);
  }
  if (kind == 7) {  // brushed metal: fine streaks along u
    let s = vnoise(vec3<f32>(uv.x * 0.5, uv.y * 120.0, z * 120.0));
    return vec2<f32>(s * 0.6, (s - 0.5) * 0.15);
  }
  if (kind == 8) {  // stone: speckles
    let n = fbm(vec3<f32>(uv * 2.0, z * 2.0));
    let s = smoothstep(0.55, 0.7, vnoise(vec3<f32>(uv * 6.0, z * 6.0)));
    return vec2<f32>(clamp(s * 0.45 + (n - 0.4) * 0.6, 0.0, 1.0), 0.0);
  }
  if (kind == 9) {  // fabric: woven
    let a = sin(uv.x * 6.2832) * sin(uv.y * 6.2832);
    return vec2<f32>(a * 0.5 + 0.5, 0.0);
  }
  return vec2<f32>(0.0, 0.0);
}

fn skyColor(d : vec3<f32>) -> vec3<f32> {
  let up = clamp(d.z, -1.0, 1.0);
  let horizon = vec3<f32>(0.86, 0.89, 0.93);
  let zenith = vec3<f32>(0.42, 0.58, 0.82);
  let ground = vec3<f32>(0.36, 0.34, 0.31);
  if (up >= 0.0) { return mix(horizon, zenith, pow(up, 0.6)); }
  return mix(horizon, ground, pow(-up, 0.4));
}

fn aces(x : vec3<f32>) -> vec3<f32> {
  let a = 2.51; let b = 0.03; let c = 2.43; let d = 0.59; let e = 0.14;
  return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3<f32>(0.0), vec3<f32>(1.0));
}
fn toLinear(c : vec3<f32>) -> vec3<f32> { return pow(c, vec3<f32>(2.2)); }

@group(2) @binding(0) var imageTex : texture_2d<f32>;
@group(2) @binding(1) var imageSampler : sampler;

@fragment fn fs_render(i : MeshOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  // Image texture from three sides (sampled first, in uniform control flow).
  let ts = max(obj.tex.y, 0.001);
  let tq = i.world / ts;
  let tx = textureSample(imageTex, imageSampler, vec2<f32>(tq.y, -tq.z));
  let ty = textureSample(imageTex, imageSampler, vec2<f32>(tq.x, -tq.z));
  let tz = textureSample(imageTex, imageSampler, vec2<f32>(tq.x, -tq.y));
  var n = normalize(i.normal);
  let v = -normalize(frame.viewDir.xyz);
  if (dot(n, v) < 0.0) { n = -n; }
  let kind = i32(obj.mat.z + 0.5);
  let size = max(obj.mat.w, 0.001);
  var metal = clamp(obj.mat.x, 0.0, 1.0);
  var rough = clamp(obj.mat.y, 0.03, 1.0);
  var base = toLinear(obj.color.rgb);
  if (obj.tex.x > 0.5) {
    var tw = pow(abs(n), vec3<f32>(4.0));
    tw = tw / (tw.x + tw.y + tw.z);
    base = base * toLinear((tx * tw.x + ty * tw.y + tz * tw.z).rgb);
  }
  if (kind != 0) {
    // Three projections, blended by how squarely the surface faces each axis.
    var w = pow(abs(n), vec3<f32>(4.0));
    w = w / (w.x + w.y + w.z);
    let q = i.world / size;
    let px = pattern2(kind, q.yz, q.x);
    let py = pattern2(kind, q.xz, q.y);
    let pz = pattern2(kind, q.xy, q.z);
    let pt = px * w.x + py * w.y + pz * w.z;
    base = mix(base, toLinear(obj.color2.rgb), clamp(pt.x, 0.0, 1.0));
    rough = clamp(rough + pt.y, 0.03, 1.0);
  }
  // Lights: a warm sun high in the south-west, a sky dome, and a weak headlight so nothing goes black.
  let sunDir = normalize(vec3<f32>(-0.45, -0.55, 0.70));
  let sunCol = vec3<f32>(1.0, 0.95, 0.86) * 2.4;
  let a = rough * rough;
  let f0 = mix(vec3<f32>(0.04), base, metal);
  let diffuseCol = base * (1.0 - metal);
  // GGX sun term.
  let h = normalize(v + sunDir);
  let nl = max(dot(n, sunDir), 0.0);
  let nv = max(dot(n, v), 0.001);
  let nh = max(dot(n, h), 0.0);
  let vh = max(dot(v, h), 0.0);
  let a2 = a * a;
  let dd = nh * nh * (a2 - 1.0) + 1.0;
  let D = a2 / (3.14159 * dd * dd);
  let k = (rough + 1.0) * (rough + 1.0) / 8.0;
  let G = (nv / (nv * (1.0 - k) + k)) * (nl / (nl * (1.0 - k) + k));
  let F = f0 + (vec3<f32>(1.0) - f0) * pow(1.0 - vh, 5.0);
  let specSun = D * G * F / max(4.0 * nv * nl, 0.001);
  // Sun shadow: 3 x 3 filtered look-up, nudged along the normal against acne.
  var lit = 1.0;
  if (frame.shadow.x > 0.5) {
    let rel = i.world - frame.camTarget.xyz + n * frame.shadow.y * 1.5;
    let sc = frame.sunViewProj * vec4<f32>(rel, 1.0);
    let suv = vec2<f32>(sc.x * 0.5 + 0.5, 0.5 - sc.y * 0.5);
    if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0 && sc.z < 1.0) {
      let texel = 1.0 / 2048.0;
      var sum = 0.0;
      for (var dx = -1; dx <= 1; dx = dx + 1) {
        for (var dy = -1; dy <= 1; dy = dy + 1) {
          sum = sum + textureSampleCompareLevel(shadowMap, shadowSampler, suv + vec2<f32>(f32(dx), f32(dy)) * texel, sc.z - 0.0005);
        }
      }
      lit = sum / 9.0;
    }
  }
  var col = (diffuseCol / 3.14159 * (vec3<f32>(1.0) - F) + specSun) * sunCol * nl * lit;
  // Sky: diffuse from the dome, reflections of the sky (blurred toward its average when rough).
  let skyDiffuse = mix(skyColor(vec3<f32>(0.0, 0.0, -1.0)), skyColor(vec3<f32>(0.0, 0.0, 1.0)), n.z * 0.5 + 0.5);
  let r = reflect(-v, n);
  let skyRefl = mix(skyColor(r), vec3<f32>(0.72, 0.76, 0.80), rough);
  let Fv = f0 + (max(vec3<f32>(1.0 - rough), f0) - f0) * pow(1.0 - nv, 5.0);
  col = col + diffuseCol * skyDiffuse * (0.7 + 0.15 * lit) + skyRefl * Fv * (1.0 - rough * 0.6);
  col = col + diffuseCol * 0.08 * nv;
  if (!front) { col = col * 0.8; }
  let mapped = pow(aces(col * 1.1), vec3<f32>(1.0 / 2.2));
  // Glass: more opaque at grazing angles.
  let alpha = select(obj.color.a, mix(obj.color.a, 1.0, pow(1.0 - nv, 3.0)), obj.color.a < 0.99);
  return vec4<f32>(mapped, alpha);
}

struct LineOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) @interpolate(flat) edge : u32,
  @location(1) rel : vec3<f32>,
};

@vertex fn vs_edge(@location(0) p : vec3<f32>, @location(1) edge : u32) -> LineOut {
  var o : LineOut;
  o.pos = frame.viewProj * vec4<f32>(p + obj.offset.xyz, 1.0);
  o.edge = edge;
  o.rel = p + obj.offset.xyz;
  return o;
}

@fragment fn fs_edge(i : LineOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  return obj.edgeColor;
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
  var pa = frame.viewProj * vec4<f32>(a + obj.offset.xyz, 1.0);
  var pb = frame.viewProj * vec4<f32>(b + obj.offset.xyz, 1.0);
  var ra = a + obj.offset.xyz;
  var rb = b + obj.offset.xyz;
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
  let half = obj.line.x * 0.5;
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
  if (obj.line.y < 0.5 && obj.line.x > 1.5) { ext = half; }
  let off = dir * select(-ext, ext, atB) + nrm * select(-half, half, up);
  p = vec4<f32>(p.xy + off / (frame.screen.xy * 0.5) * p.w, p.z + frame.screen.z * p.w, p.w);
  o.pos = p;
  o.edge = ea;
  o.rel = select(ra, rb, atB);
  o.along = select(la, lb, atB);
  if (pa.w < eps && pb.w < eps) { o.pos = vec4<f32>(2.0, 2.0, 0.0, 1.0); }
  return o;
}

fn dashEntry(k : u32) -> f32 { return obj.dash[k / 4u][k % 4u]; }

@fragment fn fs_wide(i : WideOut) -> @location(0) vec4<f32> {
  if (isClipped(i.rel)) { discard; }
  let n = u32(obj.line.y);
  if (n > 1u) {
    let mm = i.along / max(obj.line.z, 1e-9);
    let step = max(abs(dpdx(mm)) + abs(dpdy(mm)), 1e-9);   // pattern mm per pixel
    // Patterns too fine to show are drawn as a solid, lighter line.
    if (obj.line.w / step < 4.0) { return vec4<f32>(obj.edgeColor.rgb, 0.55); }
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
  return obj.edgeColor;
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
  return vec2<u32>(obj.ids.x, i.edge | 0x80000000u);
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

}  // namespace ak::render::shaders
