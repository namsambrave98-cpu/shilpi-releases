// WGSL shaders for the viewport. One language, compiled by wgpu-native to
// DXIL/HLSL on Direct3D 12, MSL on Metal and SPIR-V on Vulkan.
#pragma once

namespace ak::render::shaders {

inline const char* kViewport = R"WGSL(
struct Frame {
  viewProj : mat4x4<f32>,
  viewDir  : vec4<f32>,   // xyz: direction the camera looks
  params   : vec4<f32>,   // x: xray alpha
};
struct Obj {
  offset    : vec4<f32>,  // object local origin minus camera target (mm)
  color     : vec4<f32>,
  edgeColor : vec4<f32>,
  ids       : vec4<u32>,  // x: pick slot
};
@group(0) @binding(0) var<uniform> frame : Frame;
@group(1) @binding(0) var<uniform> obj : Obj;

struct MeshOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) normal : vec3<f32>,
  @location(1) @interpolate(flat) face : u32,
};

@vertex fn vs_mesh(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) face : u32) -> MeshOut {
  var o : MeshOut;
  o.pos = frame.viewProj * vec4<f32>(p + obj.offset.xyz, 1.0);
  o.normal = n;
  o.face = face;
  return o;
}

@fragment fn fs_mesh(i : MeshOut, @builtin(front_facing) front : bool) -> @location(0) vec4<f32> {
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
  return vec4<f32>(c, obj.color.a);
}

struct LineOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) @interpolate(flat) edge : u32,
};

@vertex fn vs_edge(@location(0) p : vec3<f32>, @location(1) edge : u32) -> LineOut {
  var o : LineOut;
  o.pos = frame.viewProj * vec4<f32>(p + obj.offset.xyz, 1.0);
  o.edge = edge;
  return o;
}

@fragment fn fs_edge(i : LineOut) -> @location(0) vec4<f32> {
  return obj.edgeColor;
}

@fragment fn fs_mesh_pick(i : MeshOut) -> @location(0) vec2<u32> {
  return vec2<u32>(obj.ids.x, i.face);
}

@fragment fn fs_edge_pick(i : LineOut) -> @location(0) vec2<u32> {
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
