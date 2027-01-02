# akriti_core: the headless geometry, document, command and file layer.
# It must never include a windowing, GPU or operating-system header, and never
# use CPU-specific intrinsics, so it builds unchanged for x64 and ARM64
# (checked by tools/check_core_portability.py in CI).
add_library(akriti_core
  src/types.cpp
  src/units.cpp
  src/document.cpp
  src/mesh.cpp
  src/mesh_io.cpp
  src/on_convert_mesh.cpp
  src/mesh_brep.cpp
  src/reverse_doctor.cpp
  src/reverse_contours.cpp
  src/reverse_auto.cpp
  src/reverse_quads.cpp
  src/reverse_skin.cpp
  src/reverse_solid.cpp
  src/reverse_exact.cpp
  src/wrap_even.cpp
  src/wrap_coarse.cpp
  src/wrap_relax.cpp
  src/wrap_net.cpp
  src/wrap_shell.cpp
  src/reverse_commands.cpp
  src/mesh_commands.cpp
  src/mesh_edit_commands.cpp
  src/mesh_edit.cpp
  src/mesh_boolean.cpp
  src/plotting.cpp
  src/layers.cpp
  src/layer_commands.cpp
  src/plot_json.cpp
  src/sections.cpp
  src/layouts.cpp
  src/layout_print.cpp
  src/layout_commands.cpp
  src/page_files.cpp
  src/pdf_writer.cpp
  src/pdf_join.cpp
  src/plotstyles.cpp
  src/sheet_templates.cpp
  src/naming.cpp
  src/geometry.cpp
  src/drafting.cpp
  src/cplanes.cpp
  src/calc.cpp
  src/cplane_commands.cpp
  src/point_mods.cpp
  src/tracking.cpp
  src/onefile.cpp
  src/annotation_style.cpp
  src/annotation_fields.cpp
  src/annotation_follow.cpp
  src/annotation_markup.cpp
  src/annotation_build.cpp
  src/annotation_commands.cpp
  src/hatching.cpp
  src/hatch_commands.cpp
  src/make2d_commands.cpp
  src/note_json.cpp
  src/sheets.cpp
  src/bim.cpp src/bim_view.cpp src/bim_plans.cpp
  src/surfaces.cpp
  src/flow.cpp
  src/review_commands.cpp
  src/modelling.cpp
  src/modelling_commands.cpp
  src/blocks.cpp
  src/block_commands.cpp
  src/curve_chain.cpp
  src/cage.cpp
  src/positions.cpp
  src/scenes.cpp
  src/lighting.cpp
  src/subd.cpp src/subd_edit.cpp src/more_commands.cpp src/subd_commands.cpp src/mesh_quad.cpp
  src/animation.cpp
  src/light_commands.cpp
  src/mesh_wrap.cpp
  src/shaping_commands.cpp
  src/primitive_commands.cpp
  src/curve_commands.cpp
  src/document_commands.cpp
  src/object_commands.cpp
  src/solid_edit_commands.cpp
  src/clash.cpp
  src/pushpull.cpp
  src/io_skp.cpp
  src/selection_commands.cpp
  src/everyday_commands.cpp
  src/cleanup_commands.cpp
  src/visibility_commands.cpp
  src/holes.cpp
  src/hole_commands.cpp
  src/nurbs_core.cpp
  src/nurbs_edit.cpp
  src/nurbs_match.cpp
  src/nurbs_joined.cpp
  src/nurbs_target.cpp
  src/nurbs_blend.cpp
  src/nurbs_sweep.cpp
  src/nurbs_sweep1.cpp
  src/nurbs_loft.cpp
  src/nurbs_network.cpp
  src/nurbs_join.cpp
  src/nurbs_commands.cpp
  src/nurbs_edit_commands.cpp
  src/xform.cpp
  src/analytic.cpp
  src/transform_commands.cpp
  src/array_commands.cpp
  src/clipping.cpp
  src/clipping_commands.cpp
  src/history.cpp
  src/materials.cpp
  src/pictures.cpp
  src/material_library.cpp
  src/material_commands.cpp
  src/procedural.cpp
  src/texture_json.cpp
  src/mapping.cpp
  src/mapping_commands.cpp
  src/unwrap.cpp
  src/edge_looks.cpp
  src/tessellate.cpp
  src/commands.cpp
  src/cursor.cpp
  src/snapgeom.cpp
  src/builtin_commands.cpp
  src/io.cpp
  src/packed.cpp src/later.cpp src/flat.cpp src/shape.cpp
  src/io_3dm.cpp
  src/on_convert_in.cpp
  src/on_convert_out.cpp
  src/io_3dm_plot.cpp
  src/io_3dm_notes.cpp
  src/io_3dm_light.cpp
  src/io_3dm_subd.cpp
  src/io_3dm_render.cpp
  src/version.cpp
  src/leave.cpp
  src/trace.cpp
  src/work.cpp
  src/graph.cpp
  src/builtin_nodes.cpp
  src/draft/entity.cpp
  src/draft/fields.cpp
  src/draft/spell.cpp
  src/draft/constrain.cpp
  src/draft/commands_constrain.cpp
  src/draft/geom2d.cpp
  src/draft/db.cpp
  src/draft/box_tree.cpp
  src/draft/text.cpp
  src/draft/shx.cpp
  src/draft/dims.cpp
  src/draft/note.cpp
  src/draft/hatch.cpp
  src/draft/display.cpp
  src/draft/file.cpp
  src/draft/files.cpp
  src/draft/engine.cpp
  src/draft/commands_draw.cpp
  src/draft/commands_modify.cpp
  src/draft/commands_layers.cpp
  src/draft/commands_annotate.cpp
  src/draft/commands_blocks.cpp
  src/draft/commands_inquiry.cpp
  src/draft/commands_view.cpp
  src/draft/commands_layout.cpp
  src/draft/commands_more.cpp
  src/draft/commands_hatch.cpp
  src/draft/commands_ref.cpp
  src/draft/commands_shape.cpp
  src/draft/commands_extra.cpp
  src/draft/commands_nest.cpp src/draft/nest_job.cpp src/draft/nest_split.cpp
  src/nesting.cpp
  src/nesting_curves.cpp
  src/draft/commands_pdf.cpp
  src/draft/sheetset.cpp
  src/draft/lisp.cpp
  src/draft/lisp_draw.cpp
  src/draft/bitmap.cpp
  src/sculpt_commands.cpp
  src/sculpt/parallel.cpp
  src/sculpt/trimesh.cpp
  src/sculpt/topo.cpp
  src/sculpt/divide.cpp
  src/sculpt/voxel.cpp
  src/sculpt/lines.cpp
  src/sculpt/dynamesh.cpp
  src/sculpt/offset.cpp
  src/sculpt/project.cpp
  src/sculpt/solid.cpp
  src/sculpt/preview.cpp
  src/sculpt/remesh.cpp
  src/sculpt/quadflow.cpp
  src/sculpt/decimate.cpp
  src/sculpt/alpha.cpp
  src/sculpt/session.cpp
  src/sculpt/contact.cpp
  src/sculpt/select.cpp
  src/sculpt/deform.cpp
  src/sculpt/in_model.cpp
  src/sculpt/bridge.cpp
  # Parts: the one engine for beams and plates (steel, 3D and BIM).
  src/parts/region.cpp
  src/parts/section.cpp
  src/parts/light.cpp
  src/parts/solid.cpp
  # Structural mode: steel members, plates, bolts, welds, joints and their output.
  src/steel/geometry.cpp
  src/steel/follow.cpp
  src/steel/json.cpp
  src/steel/commands.cpp
  src/steel/joint_settings.cpp
  src/steel/keys.cpp
  src/steel/picture.cpp
  src/steel/select.cpp
  src/steel/handles.cpp
  src/steel/component.cpp
  src/steel/numbering.cpp
  src/steel/nc.cpp
  src/steel/drawing.cpp
  src/steel/drawing_view.cpp
  src/steel/drawing_sheet.cpp
  src/steel/report.cpp
  src/steel/components/joint_helpers.cpp
  src/steel/components/plates.cpp
  src/steel/components/columns.cpp
  src/steel/components/splices.cpp
  src/steel/components/braces.cpp
)
add_library(akriti::core ALIAS akriti_core)
# The steel section packs, built into the program.
file(GLOB AKRITI_STEEL_PACKS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../library/steel/profiles-*.json")
add_custom_command(
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/steel_sections.cpp"
  COMMAND ${CMAKE_COMMAND} "-DFOLDER=${CMAKE_CURRENT_SOURCE_DIR}/../library/steel"
          "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/steel_sections.cpp"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/EmbedSteelLibrary.cmake"
  DEPENDS ${AKRITI_STEEL_PACKS} "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/EmbedSteelLibrary.cmake"
  VERBATIM)
target_sources(akriti_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/steel_sections.cpp")
target_include_directories(akriti_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
  PRIVATE src)
target_include_directories(akriti_core SYSTEM PUBLIC ${OpenCASCADE_INCLUDE_DIR})
target_include_directories(akriti_core SYSTEM PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(akriti_core
  PUBLIC ${AKRITI_OCCT_LIBS} akriti::flags
  PRIVATE nlohmann_json::nlohmann_json)
find_package(Threads REQUIRED)
target_link_libraries(akriti_core PRIVATE Threads::Threads akriti_skp)
# miniz, which akriti_skp is built with, packs .ish files too.
set_source_files_properties(src/packed.cpp PROPERTIES INCLUDE_DIRECTORIES "${skp_miniz_SOURCE_DIR}")
if(AKRITI_WITH_3DM)
  # openNURBS's bundled zlib calls back into openNURBS for memory, so on GNU-style
  # linkers the two static libraries must be scanned as a group.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE AND NOT MSVC)
    target_link_libraries(akriti_core PRIVATE "$<LINK_GROUP:RESCAN,OpenNURBS,zlib>")
  else()
    target_link_libraries(akriti_core PRIVATE OpenNURBS)
  endif()
  target_compile_definitions(akriti_core PRIVATE AKRITI_HAVE_3DM=1)
endif()
target_compile_definitions(akriti_core PRIVATE
  AKRITI_VERSION="${AKRITI_APP_VERSION}"
  AKRITI_PLATFORM="${CMAKE_SYSTEM_NAME}"
  AKRITI_ARCH_NAME="${AKRITI_ARCH}"
  AKRITI_OCCT_VERSION="${OpenCASCADE_VERSION}")
set_target_properties(akriti_core PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

# OpenCASCADE 8 deprecates the old collection typedefs (TopTools_ListOfShape ...) that
# 7.x still needs; Akriti keeps using them so it builds against both.
if(NOT MSVC)
  target_compile_options(akriti_core PRIVATE -Wno-deprecated-declarations)
  # The nester adds up overlaps with the vector unit, and runs on all cores.
  set_source_files_properties(src/nesting.cpp src/nesting_curves.cpp PROPERTIES COMPILE_OPTIONS "-O3;-fno-math-errno;-fno-trapping-math")
  set_source_files_properties(src/io_3dm.cpp src/io_3dm_plot.cpp src/io_3dm_notes.cpp src/io_3dm_render.cpp src/io_3dm_light.cpp src/io_3dm_subd.cpp src/on_convert_in.cpp src/on_convert_out.cpp src/on_convert_mesh.cpp PROPERTIES COMPILE_OPTIONS "-Wno-unknown-pragmas")
else()
  target_compile_options(akriti_core PRIVATE /wd4996)
endif()
