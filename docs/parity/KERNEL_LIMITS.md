# What OpenCASCADE does poorly, and what to use instead

Design Studio's geometry kernel is OpenCASCADE (LGPL-2.1 with the OCCT exception, free on any number of machines).
It is strong at NURBS solids and surfaces: booleans, fillets, sweeps, lofts, offsets, trimming, STEP and IGES.
These are the Rhino areas where it is weak or missing, and the open-source library planned for each.
Every library named here is under a licence that allows free use on many machines and fits Design Studio's
Apache-2.0 licence. Nothing here is built yet unless it says so.

| Rhino area | What OpenCASCADE lacks | Plan | Licence |
|---|---|---|---|
| SubD (52 commands) | No subdivision surfaces at all | openNURBS, already in Design Studio, has Rhino's SubD object: faces, edges, creases, subdivision, the smooth limit-surface mesh for display, and reading and writing SubD in .3dm files. Its public version leaves out the SubD-to-NURBS conversion, so ToNURBS needs our own code (bicubic patches for regular faces, fitted patches near extraordinary points). OpenSubdiv (Pixar) is the fallback if openNURBS's evaluator is too slow | openNURBS licence (permissive); Apache-2.0 (OpenSubdiv) |
| Mesh booleans (MeshBooleanUnion and others) | Booleans work on NURBS solids, not on triangle meshes | Manifold (robust mesh booleans) | Apache-2.0 |
| Mesh reduce and repair (ReduceMesh, FillMeshHoles, MeshRepair, UnifyMeshNormals) | Makes meshes from NURBS but has few tools to edit them | meshoptimizer for reduction; libigl for hole filling, normals and checks | MIT; MPL-2.0 |
| QuadRemesh | No quad remeshing | Instant Meshes (field-aligned quads); geogram as a second option | BSD-3-Clause; BSD-3-Clause |
| Squish, UnrollSrf of double-curved surfaces, Unwrap, UVEditor | Only exact unrolling of developable surfaces (Design Studio's UnrollSrf does planes, cylinders and cones) | libigl's LSCM and ARAP flattening for Squish and UV unwrapping; xatlas for packing texture charts | MPL-2.0; MIT |
| Rendering with ray tracing (Render, RenderInWindow) | No renderer | Design Studio already draws a Rendered viewport with its own GPU shaders. For a photo-quality Render command: Cycles (Blender's path tracer, usable as a library) or Embree plus Open Image Denoise | Apache-2.0 (all three) |
| Point clouds (PointCloud, PointCloudSection) | No point cloud type | Design Studio's own point-cloud object; PDAL and libE57Format to read LAS, PLY and E57 scans | BSD-3-Clause; Boost Software Licence |
| Cage edit, Flow, Bend, Twist, Taper on NURBS (CageEdit, FlowAlongSrf, Bend) | No space-warp tools | Own code: convert to NURBS and move the control points through the warp, as Rhino does | Design Studio's own (Apache-2.0) |
| Text with real fonts (TextObject, Text) | No font engine | FreeType for outlines (under its FreeType licence, not the GPL option) | FTL (BSD-style) |
| DWG (Open, Save, Import, Export) | No DWG | Handled in the separate 2D drafting task | see that task |

## Areas where OpenCASCADE is fine but needs our own work

- **Hidden-line Make2D**: OpenCASCADE's HLRBRep can do it; Design Studio's Make2D does not use it yet.
- **Variable fillets and chamfers** (VariableFilletSrf, VariableChamferSrf): BRepFilletAPI supports radius laws; not wired up yet.
- **G2 blends** (BlendSrf, MatchSrf, BlendCrv with curvature continuity): OpenCASCADE has no G2 blend builder; Design Studio's BlendSrf and MatchSrf work out their own control points and reach curvature continuity, exactly along untrimmed edges and within 0.00001 mm along trims.
- **Construction history** (History, HistoryUpdate): not part of any kernel; needs Design Studio's own command replay.
