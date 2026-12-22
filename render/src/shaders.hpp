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
  clip      : array<vec4<f32>, 4>,  // clipping planes: xyz normal, w its offset from the camera target
  clipInfo  : vec4<f32>,  // x: how many clipping planes
  eye       : vec4<f32>,  // the eye, from the camera target; w: 1 in perspective
  sky       : vec4<f32>,  // Rendered: background (display colour)
};
struct Obj {
  offset    : vec4<f32>,  // object local origin minus camera target (mm)
  color     : vec4<f32>,
  edgeColor : vec4<f32>,
  ids       : vec4<u32>,  // x: pick slot
  color2    : vec4<f32>,  // Rendered: highlight colour of picked objects, w: how much
  mat       : vec4<f32>,  // Rendered, without a material: y roughness, z half the size of the ground (0 = not the ground)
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

// Rendered mode is in shaders_material.hpp.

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
